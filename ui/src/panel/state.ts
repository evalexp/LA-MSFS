// Pure state reducer for the panel. Side effects (CommBus sends, timers) stay
// in App.tsx; this file is unit-testable in Node.

import type { MessageKey } from '../shared/i18n';
import type { Prefs } from '../shared/prefs';
import { DEFAULT_RATING_THRESHOLDS } from '../shared/rating';
import { DEFAULT_MONITORING, type MonitoringConfig } from '../shared/protocol';
import type {
  DiscardPayload,
  ErrorPayload,
  HistoryPage,
  HistoryStats,
  LandingRecord,
  LandingSnapshot,
  RatingThresholds,
  LandingSummary,
  StatusPayload,
} from '../shared/protocol';

export type Tab = 'landing' | 'history' | 'settings';
export type ViewStage = 'provisional' | 'final' | 'history';

export interface Notice {
  kind: 'info' | 'error';
  key?: MessageKey;
  raw?: string;
  params?: Record<string, string | number>;
}

export interface PanelState {
  connected: boolean;
  connecting: boolean;
  bridgeTimedOut: boolean;
  tab: Tab;
  status: StatusPayload;
  approachSample: StatusPayload | null;
  lastFinal: LandingRecord | null;
  liveRecord: LandingRecord | null;
  viewRecord: LandingRecord | null;
  viewStage: ViewStage | null;
  activeLandingId: string | null;
  liveRevision: number;
  history: LandingSummary[];
  historyTotal: number;
  historyStats: HistoryStats;
  historyLoading: boolean;
  historyLoadingMore: boolean;
  historyError: boolean;
  historyLoaded: boolean;
  historyExpandedId: string | null;
  historyExpandedRecord: LandingRecord | null;
  historyExpandedLoading: boolean;
  pendingHistoryDetailId: string | null;
  prefs: Prefs;
  ratingThresholds: RatingThresholds;
  monitoring: MonitoringConfig;
  deletingId: string | null;
  notice: Notice | null;
  exporting: boolean;
  clearing: boolean;
  clearConfirm: boolean;
}

export const EMPTY_STATS: HistoryStats = { count: 0, avgRateFpm: 0, avgPeakG: 0 };

export type PanelAction =
  | { type: 'prefs'; prefs: Prefs }
  | { type: 'config'; thresholds: RatingThresholds; monitoring?: MonitoringConfig }
  | { type: 'delete_start'; id: string }
  | { type: 'deleted'; id: string; stats: HistoryStats }
  | { type: 'pong' }
  | { type: 'bridge_timeout' }
  | { type: 'retry_ping' }
  | { type: 'tab'; tab: Tab }
  | { type: 'status'; status: StatusPayload }
  | { type: 'landing_current'; snapshot: LandingSnapshot }
  | { type: 'landing_live'; record: LandingRecord }
  | { type: 'landing_final'; record: LandingRecord }
  | { type: 'landing_discard'; payload?: DiscardPayload }
  | { type: 'history_request'; offset: number; append: boolean }
  | { type: 'history_page'; page: HistoryPage; append: boolean }
  | { type: 'history_error'; append: boolean }
  | { type: 'history_expand_request'; id: string }
  | { type: 'history_expand_collapse' }
  | { type: 'landing_detail'; record: LandingRecord }
  | { type: 'history_cleared' }
  | { type: 'export_request' }
  | { type: 'export_done'; ok: boolean; path?: string; error?: string }
  | { type: 'clear_request' }
  | { type: 'clear_start' }
  | { type: 'clear_cancel' }
  | { type: 'cleared' }
  | { type: 'error'; payload?: ErrorPayload }
  | { type: 'dismiss_notice' }
  | { type: 'back_to_latest' };

export function initialPanelState(prefs: Prefs): PanelState {
  return {
    connected: false,
    connecting: true,
    bridgeTimedOut: false,
    tab: 'landing',
    status: { state: 'idle' },
    approachSample: null,
    lastFinal: null,
    liveRecord: null,
    viewRecord: null,
    viewStage: null,
    activeLandingId: null,
    liveRevision: 0,
    history: [],
    historyTotal: 0,
    historyStats: EMPTY_STATS,
    historyLoading: false,
    historyLoadingMore: false,
    historyError: false,
    historyLoaded: false,
    historyExpandedId: null,
    historyExpandedRecord: null,
    historyExpandedLoading: false,
    pendingHistoryDetailId: null,
    prefs,
    ratingThresholds: { ...DEFAULT_RATING_THRESHOLDS },
    monitoring: { ...DEFAULT_MONITORING },
    deletingId: null,
    notice: null,
    exporting: false,
    clearing: false,
    clearConfirm: false,
  };
}

function mergePage(state: PanelState, page: HistoryPage, append: boolean): PanelState {
  if (!append || page.offset <= 0) {
    const items = page.items.slice(0, 20);
    // A resume refresh should not hide pages already loaded by the user if
    // the history head and count are unchanged.
    const sameHead = page.total === state.historyTotal && items.length > 0 &&
      state.history.length > items.length && items.every((row, i) => row.id === state.history[i].id);
    const history = sameHead ? items.concat(state.history.slice(items.length)) : items;
    const keepExpanded = state.historyExpandedId && history.some(row => row.id === state.historyExpandedId);
    return {
      ...state,
      history,
      historyExpandedId: keepExpanded ? state.historyExpandedId : null,
      historyExpandedRecord: keepExpanded ? state.historyExpandedRecord : null,
      historyExpandedLoading: !!keepExpanded && state.historyExpandedLoading,
      pendingHistoryDetailId: keepExpanded ? state.pendingHistoryDetailId : null,
      historyTotal: page.total,
      historyStats: page.stats ?? EMPTY_STATS,
      historyLoading: false,
      historyLoadingMore: false,
      historyError: false,
      historyLoaded: true,
    };
  }
  const seen = new Set(state.history.map((s) => s.id));
  const merged = state.history.slice();
  for (const item of page.items) {
    if (!seen.has(item.id)) {
      seen.add(item.id);
      merged.push(item);
    }
  }
  return {
    ...state,
    history: merged,
    historyTotal: page.total,
    historyStats: page.stats ?? state.historyStats,
    historyLoading: false,
    historyLoadingMore: false,
    historyError: false,
    historyLoaded: true,
  };
}

function mergeFinalIntoHistory(state: PanelState, record: LandingRecord): PanelState {
  // Keep the list responsive even before the refreshed page arrives.
  const summary: LandingSummary = {
    id: record.id,
    savedAtUtc: record.savedAtUtc,
    touchdownUtc: record.touchdownUtc,
    aircraftTitle: record.aircraft.title,
    aircraftModel: record.aircraft.atcModel,
    airportIdent: record.airport?.ident ?? '',
    airportName: record.airport?.name ?? '',
    runwayDesignator: record.runway?.designator ?? '',
    rateFpm: record.touchdown.rateFpm,
    peakG: record.touchdown.peakG,
    worstRateFpm: record.worst.rateFpm,
    worstPeakG: record.worst.peakG,
    bounceCount: record.bounceCount,
    rating: record.rating,
  };
  const exists = state.history.some((s) => s.id === record.id);
  const history = exists
    ? state.history.map((s) => (s.id === record.id ? summary : s))
    : [summary, ...state.history];
  return { ...state, history };
}

export function panelReducer(state: PanelState, action: PanelAction): PanelState {
  switch (action.type) {
    case 'prefs':
      return { ...state, prefs: action.prefs };

    case 'config': {
      const monitoring = action.monitoring ?? state.monitoring;
      return {
        ...state, monitoring, ratingThresholds: action.thresholds,
        status: monitoring.monitoringEnabled ? state.status : { state: 'idle' },
        approachSample: monitoring.monitoringEnabled ? state.approachSample : null,
      };
    }

    case 'pong':
      return { ...state, connected: true, connecting: false, bridgeTimedOut: false };

    case 'bridge_timeout':
      return state.connected ? state : { ...state, connecting: false, bridgeTimedOut: true };

    case 'retry_ping':
      return { ...state, connecting: true, bridgeTimedOut: false };

    case 'tab':
      return { ...state, tab: action.tab };

    case 'status': {
      const status = action.status;
      if (!state.monitoring.monitoringEnabled) return state;
      // The touchdown status precedes the first provisional record. Keep the
      // current readings until it arrives so the previous flight never flashes.
      const approachSample = status.state === 'approach' ? status
        : status.state === 'touchdown' ? state.approachSample : null;
      return { ...state, status, approachSample };
    }

    case 'landing_current': {
      const { status, record } = action.snapshot;
      // Restoring a panel is not a new landing. Do not touch history, the
      // selected tab, an expanded row, or in-flight history requests.
      if (record?.stage === 'provisional') {
        if (state.lastFinal?.id === record.id) return state;
        return panelReducer({ ...state, status, lastFinal: null }, { type: 'landing_live', record });
      }
      return {
        ...state, status,
        approachSample: status.state === 'approach' ? status : null,
        lastFinal: record, liveRecord: null, activeLandingId: null, liveRevision: 0,
        viewRecord: record, viewStage: record ? 'final' : null,
      };
    }

    case 'landing_live': {
      const record = action.record;
      if (record.id === state.lastFinal?.id) return state;
      if (record.id === state.activeLandingId && typeof record.revision === 'number') {
        if (record.revision < state.liveRevision) return state;
      }
      const revision = typeof record.revision === 'number' ? record.revision : 0;
      return {
        ...state,
        approachSample: null,
        liveRecord: record,
        viewRecord: record,
        viewStage: 'provisional',
        activeLandingId: record.id,
        liveRevision: revision,
        notice: state.notice?.kind === 'error' ? null : state.notice,
      };
    }

    case 'landing_final': {
      const record = action.record;
      const withHistory = mergeFinalIntoHistory(state, record);
      return {
        ...withHistory,
        approachSample: null,
        lastFinal: record,
        liveRecord: null,
        activeLandingId: null,
        liveRevision: 0,
        viewRecord: record,
        viewStage: 'final',
        historyLoading: false,
        historyLoadingMore: false,
        historyError: false,
        notice: state.notice?.kind === 'error' ? null : state.notice,
      };
    }

    case 'landing_discard': {
      const discardId = action.payload?.id;
      const active = state.activeLandingId;
      if (discardId && active && discardId !== active) return state;
      if (!active && state.viewStage !== 'provisional') return { ...state, status: { state: 'idle' }, approachSample: null };
      return {
        ...state,
        approachSample: null,
        liveRecord: null,
        activeLandingId: null,
        liveRevision: 0,
        viewRecord: state.lastFinal,
        viewStage: state.lastFinal ? 'final' : null,
        status: { state: 'idle' },
      };
    }

    case 'history_request':
      return {
        ...state,
        historyLoading: !action.append,
        historyLoadingMore: action.append,
        historyError: false,
      };

    case 'history_page':
      return mergePage(state, action.page, action.append);

    case 'history_error':
      return action.append
        ? { ...state, historyLoadingMore: false, historyError: true }
        : { ...state, historyLoading: false, historyError: true, historyLoaded: true };

    case 'history_expand_request':
      return {
        ...state,
        historyExpandedId: action.id,
        historyExpandedRecord: null,
        historyExpandedLoading: true,
        pendingHistoryDetailId: action.id,
      };

    case 'history_expand_collapse':
      return {
        ...state,
        historyExpandedId: null,
        historyExpandedRecord: null,
        historyExpandedLoading: false,
        pendingHistoryDetailId: null,
      };

    case 'landing_detail': {
      const record = action.record;
      let next = state;
      let changed = false;
      if (state.pendingHistoryDetailId && state.pendingHistoryDetailId === record.id) {
        next = {
          ...next,
          historyExpandedId: record.id,
          historyExpandedRecord: record,
          historyExpandedLoading: false,
          pendingHistoryDetailId: null,
        };
        changed = true;
      }
      return changed ? next : state;
    }

    case 'delete_start':
      return { ...state, deletingId: action.id, notice: null };

    case 'deleted': {
      const next = state.historyExpandedId === action.id
        ? panelReducer(state, { type: 'history_expand_collapse' }) : state;
      const history = next.history.slice();
      const index = history.findIndex((row) => row.id === action.id);
      if (index >= 0) history.splice(index, 1);
      const removeView = next.viewRecord?.id === action.id && next.viewStage !== 'provisional';
      return {
        ...next, history, deletingId: null,
        historyStats: action.stats, historyTotal: action.stats.count,
        lastFinal: next.lastFinal?.id === action.id ? null : next.lastFinal,
        viewRecord: removeView ? null : next.viewRecord,
        viewStage: removeView ? null : next.viewStage,
      };
    }

    case 'history_cleared':
      return {
        ...state,
        history: [],
        historyTotal: 0,
        historyStats: EMPTY_STATS,
        historyLoading: false,
        historyLoadingMore: false,
        historyError: false,
        historyLoaded: true,
        historyExpandedId: null,
        historyExpandedRecord: null,
        historyExpandedLoading: false,
        pendingHistoryDetailId: null,
      };

    case 'export_request':
      return { ...state, exporting: true, notice: null };

    case 'export_done':
      if (action.ok) {
        return {
          ...state,
          exporting: false,
          notice: { kind: 'info', key: 'settings.exportedPath', params: { path: action.path ?? '' } },
        };
      }
      return { ...state, exporting: false, notice: { kind: 'error', key: 'error.exportFailed' } };

    case 'clear_request':
      return { ...state, clearConfirm: true };

    case 'clear_start':
      return { ...state, clearConfirm: false, clearing: true, notice: null };

    case 'clear_cancel':
      return { ...state, clearConfirm: false };

    case 'cleared':
      return {
        ...state,
        deletingId: null,
        clearing: false,
        clearConfirm: false,
        history: [],
        historyTotal: 0,
        historyStats: EMPTY_STATS,
        historyLoading: false,
        historyLoadingMore: false,
        historyError: false,
        historyLoaded: true,
        lastFinal: null,
        // Clearing saved history cannot cancel an ongoing touchdown.
        viewRecord: state.liveRecord,
        viewStage: state.liveRecord ? 'provisional' : null,
        historyExpandedId: null,
        historyExpandedRecord: null,
        historyExpandedLoading: false,
        pendingHistoryDetailId: null,
        notice: { kind: 'info', key: 'settings.cleared' },
      };

    case 'error': {
      const code = action.payload?.code;
      let key: MessageKey = 'error.generic';
      if (code === 'not_found') key = 'error.notFound';
      else if (code === 'export_failed') key = 'error.exportFailed';
      else if (code === 'invalid_thresholds') key = 'error.invalidThresholds';
      else if (code === 'offline') key = 'error.offline';
      else if (code === 'delete_failed') key = 'error.deleteFailed';
      else if (code === 'config_save_failed' || code === 'monitor_failed' || code === 'invalid_config') key = 'error.configFailed';
      return {
        ...state,
        deletingId: null,
        exporting: false,
        clearing: false,
        pendingHistoryDetailId: code === 'not_found' ? null : state.pendingHistoryDetailId,
        historyExpandedLoading: code === 'not_found' ? false : state.historyExpandedLoading,
        historyExpandedId: code === 'not_found' && !state.historyExpandedRecord ? null : state.historyExpandedId,
        notice: { kind: 'error', key },
      };
    }

    case 'dismiss_notice':
      return { ...state, notice: null };

    case 'back_to_latest': {
      if (state.liveRecord) {
        return { ...state, viewRecord: state.liveRecord, viewStage: 'provisional' };
      }
      if (state.lastFinal) {
        return { ...state, viewRecord: state.lastFinal, viewStage: 'final' };
      }
      return state;
    }

    default:
      return state;
  }
}
