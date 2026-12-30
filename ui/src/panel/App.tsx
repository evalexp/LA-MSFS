import { useCallback, useEffect, useLayoutEffect, useMemo, useReducer, useRef } from 'preact/hooks';

import { createCommBusBridge, isDemoMode, type Bridge } from '../shared/bridge';
import { createDemoBridge } from '../shared/demoBridge';
import { resolveLocale, t } from '../shared/i18n';
import { loadPrefs, savePrefs, type Prefs } from '../shared/prefs';
import { parseRatingConfigPayload } from '../shared/rating';
import {
  isHistoryPage,
  isLandingRecord,
  isMonitoringConfig,
  isObject,
  type MonitoringConfig,
  PAGE_SIZE,
  UI_COMMANDS,
  WASM_EVENTS,
  type DiscardPayload,
  type ErrorPayload,
  type HistoryPage,
  type RatingThresholds,
  type StatusPayload,
  parseLandingSnapshot,
  parseStatus,
} from '../shared/protocol';
import {
  formatApproach,
  formatHistoryRows,
  formatHistoryStats,
  formatResult,
  currentStatusKey,
  type ResultStage,
} from '../shared/viewModel';
import { HistoryView, EmptyState } from './HistoryView';
import { AlertIcon, CloseIcon, HistoryIcon, PlaneIcon, SettingsIcon } from './icons';
import { LandingView } from './LandingView';
import { panelReducer, initialPanelState, type Tab } from './state';
import { SettingsView } from './SettingsView';


const PING_TIMEOUT_MS = 1800;

// The native window is shared by all tabs. Only sync its outer bounds on
// activation or resize. Updating its height on content changes flashes the view.
let boundsRaf = 0;
let lastBoundsDiag = '';

function notifyPanelBounds(bridge?: Bridge | null): void {
  const panel = document.getElementById('la-panel') as
    | (HTMLElement & {
        panelID?: string;
        sendRect?: () => void;
      })
    | null;
  if (!panel) return;
  // MSFS can copy the toolbar label over the window title during setup.
  if (panel.getAttribute('title') !== 'LA-MSFS') panel.setAttribute('title', 'LA-MSFS');
  if (!panel.panelID || typeof panel.sendRect !== 'function') return;
  // Native sendRect also calls sendUpdatePanelSize for an active panel.
  panel.sendRect();
  if (bridge && !panel.classList.contains('Dragging')) {
    const rect = panel.getBoundingClientRect();
    const w = window as unknown as { screenHeight?: number; virtualHeight?: number };
    const activeTab = document.querySelector('.la-tab.is-active');
    const tab = activeTab && activeTab.textContent ? activeTab.textContent.trim() : '';
    const msg =
      'layout inner=' + window.innerWidth + 'x' + window.innerHeight +
      ' screenH=' + (typeof w.screenHeight === 'number' ? Math.round(w.screenHeight) : 0) +
      ' virtualH=' + (typeof w.virtualHeight === 'number' ? Math.round(w.virtualHeight) : 0) +
      ' panel=' + Math.round(rect.width) + 'x' + Math.round(rect.height) +
      ' resize=' + panel.getAttribute('resize') +
      ' top=' + Math.round(rect.top) +
      ' cls=' + panel.className +
      ' tab=' + tab;
    if (msg !== lastBoundsDiag) {
      lastBoundsDiag = msg;
      bridge.send(UI_COMMANDS.diag, { msg });
    }
  }
}

function schedulePanelBoundsNotify(bridge?: Bridge | null): void {
  if (boundsRaf) window.cancelAnimationFrame(boundsRaf);
  boundsRaf = window.requestAnimationFrame(() => {
    boundsRaf = 0;
    notifyPanelBounds(bridge);
  });
}

export function App() {
  const [state, dispatch] = useReducer(panelReducer, undefined, () =>
    initialPanelState(loadPrefs()),
  );
  const contentRef = useRef<HTMLElement>(null);
  const bridgeRef = useRef<Bridge | null>(null);
  const diagnosticsRef = useRef(false);
  const tabRef = useRef<Tab>('landing');
  const latestApproachRef = useRef<StatusPayload | null>(null);
  const pongRef = useRef(false);
  const pingTimerRef = useRef<number | null>(null);
  const prefsRef = useRef(state.prefs);
  const prefsChangedRef = useRef(false);
  prefsRef.current = state.prefs;

  const clearPingTimer = useCallback(() => {
    if (pingTimerRef.current !== null) {
      window.clearTimeout(pingTimerRef.current);
      pingTimerRef.current = null;
    }
  }, []);

  const requestHistory = useCallback((offset: number, append: boolean) => {
    const bridge = bridgeRef.current;
    if (!bridge) return;
    dispatch({ type: 'history_request', offset, append });
    bridge.send(UI_COMMANDS.historyGet, { offset, limit: PAGE_SIZE });
  }, []);

  const startPing = useCallback(() => {
    const bridge = bridgeRef.current;
    if (!bridge) return;
    pongRef.current = false;
    clearPingTimer();
    dispatch({ type: 'retry_ping' });
    bridge.send(UI_COMMANDS.ping, {});
    pingTimerRef.current = window.setTimeout(() => {
      pingTimerRef.current = null;
      if (!pongRef.current) {
        console.warn('[LA-MSFS] WASM bridge timeout: no pong');
        dispatch({ type: 'bridge_timeout' });
      }
    }, PING_TIMEOUT_MS);
  }, [clearPingTimer]);

  useEffect(() => {
    const bridge = isDemoMode() ? createDemoBridge() : createCommBusBridge();
    bridgeRef.current = bridge;

    const syncFlight = () => {
      bridge.send(UI_COMMANDS.landingCurrentGet, {});
      requestHistory(0, false);
    };

    bridge.on(WASM_EVENTS.pong, () => {
      pongRef.current = true;
      if (pingTimerRef.current !== null) {
        window.clearTimeout(pingTimerRef.current);
        pingTimerRef.current = null;
      }
      dispatch({ type: 'pong' });
      bridge.send(UI_COMMANDS.configGet, {});
      syncFlight();
    });

    bridge.on(WASM_EVENTS.config, (payload) => {
      const thresholds = parseRatingConfigPayload(payload);
      if (thresholds && isMonitoringConfig(payload)) {
        const { monitoringEnabled, diagnosticsEnabled, approachAglFt } = payload;
        if (!monitoringEnabled) latestApproachRef.current = null;
        if (diagnosticsRef.current !== diagnosticsEnabled) {
          diagnosticsRef.current = diagnosticsEnabled;
          lastBoundsDiag = '';
          schedulePanelBoundsNotify(diagnosticsEnabled ? bridge : null);
        }
        dispatch({ type: 'config', thresholds, monitoring: { monitoringEnabled, diagnosticsEnabled, approachAglFt } });
      }
    });

    bridge.on(WASM_EVENTS.status, (payload) => {
      const status = parseStatus(payload);
      if (!status) return;
      // Off the landing tab only transitions affect the status indicator.
      const updating = latestApproachRef.current !== null && status.state === 'approach';
      latestApproachRef.current = status.state === 'approach' ? status : null;
      if (!updating || tabRef.current === 'landing') dispatch({ type: 'status', status });
    });

    bridge.on(WASM_EVENTS.landingCurrent, (payload) => {
      const snapshot = parseLandingSnapshot(payload);
      if (!snapshot) return;
      latestApproachRef.current = snapshot.status.state === 'approach' ? snapshot.status : null;
      dispatch({ type: 'landing_current', snapshot });
    });

    bridge.on(WASM_EVENTS.landingLive, (payload) => {
      if (isLandingRecord(payload)) dispatch({ type: 'landing_live', record: payload });
    });

    bridge.on(WASM_EVENTS.landingFinal, (payload) => {
      if (isLandingRecord(payload)) {
        dispatch({ type: 'landing_final', record: payload });
        requestHistory(0, false);
      }
    });

    bridge.on(WASM_EVENTS.landingDiscard, (payload) => {
      const discard: DiscardPayload = isObject(payload)
        ? { id: typeof payload.id === 'string' ? payload.id : undefined, reason: typeof payload.reason === 'string' ? payload.reason : undefined }
        : {};
      dispatch({ type: 'landing_discard', payload: discard });
    });

    bridge.on(WASM_EVENTS.historyPage, (payload) => {
      if (isHistoryPage(payload)) {
        const page = payload as HistoryPage;
        dispatch({ type: 'history_page', page, append: page.offset > 0 });
      }
    });

    bridge.on(WASM_EVENTS.landingDetail, (payload) => {
      if (isLandingRecord(payload)) dispatch({ type: 'landing_detail', record: payload });
    });

    bridge.on(WASM_EVENTS.historyDeleted, (payload) => {
      if (!isObject(payload) || typeof payload.id !== 'string' || !isObject(payload.stats)) return;
      const { count, avgRateFpm, avgPeakG } = payload.stats;
      if (typeof count !== 'number' || typeof avgRateFpm !== 'number' || typeof avgPeakG !== 'number') return;
      dispatch({ type: 'deleted', id: payload.id, stats: { count, avgRateFpm, avgPeakG } });
    });

    bridge.on(WASM_EVENTS.historyCleared, () => {
      dispatch({ type: 'cleared' });
    });

    bridge.on(WASM_EVENTS.exportDone, (payload) => {
      const obj = isObject(payload) ? payload : {};
      dispatch({
        type: 'export_done',
        ok: obj.ok === true,
        path: typeof obj.path === 'string' ? obj.path : undefined,
        error: typeof obj.error === 'string' ? obj.error : undefined,
      });
    });

    bridge.on(WASM_EVENTS.error, (payload) => {
      const err: ErrorPayload = isObject(payload)
        ? {
            code: typeof payload.code === 'string' ? payload.code : undefined,
            message: typeof payload.message === 'string' ? payload.message : undefined,
            id: typeof payload.id === 'string' ? payload.id : undefined,
          }
        : {};
      console.warn('[LA-MSFS] WASM error', err);
      dispatch({ type: 'error', payload: err });
    });

    // A toolbar panel may be suspended without being unmounted. CommBus does
    // not buffer missed events. Coalesce visibility/activation/restore signals.
    const panel = document.getElementById('la-panel');
    let refreshTimer: number | null = null;
    const onResume = () => {
      if (refreshTimer !== null) return;
      refreshTimer = window.setTimeout(() => {
        refreshTimer = null;
        if (pongRef.current) syncFlight();
        else if (pingTimerRef.current === null) startPing();
      }, 0);
    };
    const onVisibility = () => { if (!document.hidden) onResume(); };
    panel?.addEventListener('panelActive', onResume);
    document.addEventListener('visibilitychange', onVisibility);
    // MSFS can also restore visibility or unminimize without panelActive.
    const isHidden = () => panel?.classList.contains('minimized') || panel?.classList.contains('panelInvisible');
    let hidden = isHidden();
    const observer = panel && typeof MutationObserver !== 'undefined' ? new MutationObserver(() => {
      const next = isHidden();
      if (hidden && !next) onResume();
      hidden = next;
    }) : null;
    if (panel && observer) observer.observe(panel, { attributes: true, attributeFilter: ['class'] });
    startPing();

    return () => {
      panel?.removeEventListener('panelActive', onResume);
      document.removeEventListener('visibilitychange', onVisibility);
      observer?.disconnect();
      if (refreshTimer !== null) window.clearTimeout(refreshTimer);
      clearPingTimer();
      bridge.dispose();
      bridgeRef.current = null;
    };
  }, [clearPingTimer, requestHistory, startPing]);

  // If deletions exhaust the loaded slice, fetch the next remaining records.
  useEffect(() => {
    if (state.history.length === 0 && state.historyTotal > 0 && !state.historyLoading && !state.historyError) {
      requestHistory(0, false);
    }
  }, [state.history.length, state.historyTotal, state.historyLoading, state.historyError, requestHistory]);

  // Info notices (export / cleared) are transient; errors stay until dismissed.
  useEffect(() => {
    if (!state.notice || state.notice.kind !== 'info') return undefined;
    const timer = window.setTimeout(() => dispatch({ type: 'dismiss_notice' }), 5000);
    return () => window.clearTimeout(timer);
  }, [state.notice]);

  // dataStorage.js may finish initializing after the panel mounts. Reload
  // prefs once it is ready; if the user already changed a setting, push the
  // current value into dataStorage instead of overwriting it.
  useEffect(() => {
    const syncPrefs = () => {
      if (prefsChangedRef.current) {
        savePrefs(prefsRef.current);
        return;
      }
      const stored = loadPrefs();
      const current = prefsRef.current;
      if (stored.units !== current.units || stored.language !== current.language) {
        dispatch({ type: 'prefs', prefs: stored });
      }
    };
    document.addEventListener('dataStorageReady', syncPrefs);
    // Fallback in case the event fired between mount and this effect.
    const retry = window.setTimeout(syncPrefs, 750);
    return () => {
      document.removeEventListener('dataStorageReady', syncPrefs);
      window.clearTimeout(retry);
    };
  }, []);

  // MSFS owns mouse capture for both axes, including drags outside the view.
  useEffect(() => {
    const panel = document.getElementById('la-panel');
    if (!panel) return undefined;
    const syncBounds = () => schedulePanelBoundsNotify(diagnosticsRef.current ? bridgeRef.current : null);
    syncBounds();
    panel.addEventListener('panelActive', syncBounds);
    panel.addEventListener('endResizeElement', syncBounds);
    window.addEventListener('resize', syncBounds);
    const t1 = window.setTimeout(syncBounds, 120);
    const t2 = window.setTimeout(syncBounds, 600);
    return () => {
      panel.removeEventListener('panelActive', syncBounds);
      panel.removeEventListener('endResizeElement', syncBounds);
      window.removeEventListener('resize', syncBounds);
      window.clearTimeout(t1);
      window.clearTimeout(t2);
      if (boundsRaf) window.cancelAnimationFrame(boundsRaf);
      boundsRaf = 0;
    };
  }, []);

  const showApproach = state.tab === 'landing' && state.connected && !!state.approachSample;
  useLayoutEffect(() => {
    if (contentRef.current) contentRef.current.scrollTop = 0;
  }, [state.tab, showApproach]);

  const locale = resolveLocale(state.prefs.language, typeof navigator !== 'undefined' ? navigator.language : 'en');
  const enabled = state.monitoring.monitoringEnabled;
  const view = showApproach && state.approachSample
    ? formatApproach(state.approachSample, state.prefs, locale)
    : state.tab === 'landing' && state.viewRecord && state.viewStage
      ? formatResult(state.viewRecord, state.prefs, locale, state.viewStage as ResultStage)
      : null;
  const latestRecord = state.liveRecord ?? state.lastFinal;
  const canBackToLatest = Boolean(
    latestRecord &&
      state.viewRecord &&
      (state.viewStage === 'history' || state.viewRecord.id !== latestRecord.id),
  );

  const onUpdatePrefs = (patch: Partial<Prefs>) => {
    const next: Prefs = { ...state.prefs, ...patch };
    prefsChangedRef.current = true;
    savePrefs(next);
    dispatch({ type: 'prefs', prefs: next });
  };

  const onToggleHistory = (id: string) => {
    if (state.historyExpandedId === id) {
      dispatch({ type: 'history_expand_collapse' });
      return;
    }
    dispatch({ type: 'history_expand_request', id });
    bridgeRef.current?.send(UI_COMMANDS.landingGet, { id });
  };

  const onUpdateRatingThresholds = (thresholds: RatingThresholds) => {
    bridgeRef.current?.send(UI_COMMANDS.configSet, { rating: thresholds });
  };

  const onUpdateMonitoring = (patch: Partial<MonitoringConfig>) => {
    bridgeRef.current?.send(UI_COMMANDS.configSet, patch);
  };

  const onDelete = (id: string) => {
    if (!state.connected || state.deletingId || state.clearing) return;
    dispatch({ type: 'delete_start', id });
    bridgeRef.current?.send(UI_COMMANDS.historyDelete, { id });
  };

  const onExport = () => {
    dispatch({ type: 'export_request' });
    bridgeRef.current?.send(UI_COMMANDS.exportCsv, { format: 'csv' });
  };

  const onClearRequest = () => dispatch({ type: 'clear_request' });
  const onClearConfirm = () => {
    dispatch({ type: 'clear_start' });
    bridgeRef.current?.send(UI_COMMANDS.historyClear, {});
  };
  const onClearCancel = () => dispatch({ type: 'clear_cancel' });

  const onLoadMore = () => {
    if (state.historyLoading || state.historyLoadingMore) return;
    requestHistory(state.history.length, true);
  };
  const onRetryHistory = () => {
    if (state.historyLoading || state.historyLoadingMore) return;
    if (state.history.length > 0) requestHistory(state.history.length, true);
    else requestHistory(0, false);
  };

  const selectTab = (tab: Tab) => {
    tabRef.current = tab;
    dispatch({ type: 'tab', tab });
    if (tab === 'landing' && latestApproachRef.current) {
      dispatch({ type: 'status', status: latestApproachRef.current });
    }
  };

  const statusKey = state.connected && !enabled ? 'status.disabled' : currentStatusKey(state.connected, state.status);
  const statusClass = !state.connected || !enabled
    ? 'offline'
    : state.status.state === 'approach'
      ? 'approach'
      : state.status.state === 'touchdown' || state.status.state === 'rollout'
        ? 'recording'
        : 'idle';

  const noticeText = state.notice
    ? state.notice.raw ?? (state.notice.key ? t(locale, state.notice.key, state.notice.params) : '')
    : '';

  // Approach telemetry must not reformat up to 500 history rows on every update.
  const historyRows = useMemo(() => formatHistoryRows(state.history, state.prefs, locale),
    [state.history, state.prefs, locale]);
  const historySummary = useMemo(() => formatHistoryStats(state.historyStats, state.prefs, locale),
    [state.historyStats, state.prefs, locale]);
  const historyDetailView = useMemo(() => state.historyExpandedRecord
    ? formatResult(state.historyExpandedRecord, state.prefs, locale, 'history')
    : null, [state.historyExpandedRecord, state.prefs, locale]);

  return (
    <div class="la-panel">
      <header class="la-tabs" role="tablist" aria-label={t(locale, 'app.title')}>
        <button
          type="button"
          role="tab"
          aria-selected={state.tab === 'landing'}
          class={`la-tab${state.tab === 'landing' ? ' is-active' : ''}`}
          onClick={() => selectTab('landing')}
        >
          <PlaneIcon size={15} />
          <span>{t(locale, 'tab.landing')}</span>
        </button>
        <button
          type="button"
          role="tab"
          aria-selected={state.tab === 'history'}
          class={`la-tab${state.tab === 'history' ? ' is-active' : ''}`}
          onClick={() => selectTab('history')}
        >
          <HistoryIcon size={15} />
          <span>{t(locale, 'tab.history')}</span>
        </button>
        <button
          type="button"
          role="tab"
          aria-selected={state.tab === 'settings'}
          class={`la-tab${state.tab === 'settings' ? ' is-active' : ''}`}
          onClick={() => selectTab('settings')}
        >
          <SettingsIcon size={15} />
          <span>{t(locale, 'tab.settings')}</span>
        </button>
        <span class={`status-pill status-${statusClass}`} aria-live="polite">
          <span class="status-dot" aria-hidden="true" />
          <span>{t(locale, statusKey)}</span>
        </span>
      </header>

      {!state.connected && state.bridgeTimedOut ? (
        <div class="offline-banner" role="alert">
          <AlertIcon size={16} />
          <span class="offline-text">{t(locale, 'error.offline')}</span>
          <button type="button" class="link-btn accent" onClick={startPing}>
            {t(locale, 'history.retry')}
          </button>
        </div>
      ) : null}

      {state.notice ? (
        <div class={`notice-bar ${state.notice.kind}`} role={state.notice.kind === 'error' ? 'alert' : 'status'}>
          <span class="notice-text">{noticeText}</span>
          <button
            type="button"
            class="notice-close"
            aria-label={t(locale, 'common.dismiss')}
            onClick={() => dispatch({ type: 'dismiss_notice' })}
          >
            <CloseIcon size={13} />
          </button>
        </div>
      ) : null}

      <main ref={contentRef} class="la-content" role="tabpanel">
        {state.tab === 'landing' ? (
          view ? (
            <LandingView
              view={view}
              locale={locale}
              canBackToLatest={canBackToLatest}
              onViewHistory={() => selectTab('history')}
              onBackToLatest={() => dispatch({ type: 'back_to_latest' })}
            />
          ) : (
            <EmptyState locale={locale} disabled={!enabled} />
          )
        ) : null}

        {state.tab === 'history' ? (
          <HistoryView
            locale={locale}
            rows={historyRows}
            summary={historySummary}
            loading={state.historyLoading}
            loadingMore={state.historyLoadingMore}
            error={state.historyError}
            loadedCount={state.history.length}
            total={state.historyTotal}
            expandedId={state.historyExpandedId}
            expandedLoading={state.historyExpandedLoading}
            expandedView={historyDetailView}
            onToggle={onToggleHistory}
            onDelete={onDelete}
            deleteDisabled={!state.connected || !!state.deletingId || state.clearing || state.historyLoadingMore || state.historyLoading}
            onLoadMore={onLoadMore}
            onRetry={onRetryHistory}
          />
        ) : null}

        {state.tab === 'settings' ? (
          <SettingsView
            state={state}
            locale={locale}
            onUpdatePrefs={onUpdatePrefs}
            onUpdateRatingThresholds={onUpdateRatingThresholds}
            onUpdateMonitoring={onUpdateMonitoring}
            onExport={onExport}
            onClearRequest={onClearRequest}
            onClearConfirm={onClearConfirm}
            onClearCancel={onClearCancel}
          />
        ) : null}
      </main>
    </div>
  );
}
