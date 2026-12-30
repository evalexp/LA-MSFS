import { useEffect, useState } from 'preact/hooks';

import { t, type Locale } from '../shared/i18n';
import type { Prefs } from '../shared/prefs';
import type { LanguagePref } from '../shared/i18n';
import type { MonitoringConfig, Rating, RatingThresholds } from '../shared/protocol';
import {
  DEFAULT_RATING_THRESHOLDS,
  formatThresholdG,
  formatThresholdRate,
  isValidRatingThresholds,
  parseThresholdG,
  parseThresholdRate,
} from '../shared/rating';
import { approachHeightInput, distanceUnit, parseApproachHeight, rateUnit, type UnitSystem } from '../shared/units';
import type { PanelState } from './state';
import { ratingView } from '../shared/viewModel';
import { RatingChip } from './RatingChip';
import { DownloadIcon } from './icons';

interface Option<T extends string | number> {
  value: T;
  label: string;
}

interface ThresholdDraft {
  rateSmooth: string;
  rateStable: string;
  rateFirm: string;
  gSmooth: string;
  gStable: string;
  gFirm: string;
}

type DraftKey = keyof ThresholdDraft;

function toDraft(thresholds: RatingThresholds, units: UnitSystem): ThresholdDraft {
  return {
    rateSmooth: formatThresholdRate(thresholds.rateSmoothFpm, units),
    rateStable: formatThresholdRate(thresholds.rateStableFpm, units),
    rateFirm: formatThresholdRate(thresholds.rateFirmFpm, units),
    gSmooth: formatThresholdG(thresholds.gSmooth),
    gStable: formatThresholdG(thresholds.gStable),
    gFirm: formatThresholdG(thresholds.gFirm),
  };
}

function parseDraft(draft: ThresholdDraft, units: UnitSystem, base: RatingThresholds): RatingThresholds | null {
  const parseRate = (text: string, original: number): number | null => {
    if (text.trim() === formatThresholdRate(original, units)) return original;
    return parseThresholdRate(text, units);
  };
  const parseG = (text: string, original: number): number | null => {
    if (text.trim() === formatThresholdG(original)) return original;
    return parseThresholdG(text);
  };
  const rateSmoothFpm = parseRate(draft.rateSmooth, base.rateSmoothFpm);
  const rateStableFpm = parseRate(draft.rateStable, base.rateStableFpm);
  const rateFirmFpm = parseRate(draft.rateFirm, base.rateFirmFpm);
  const gSmooth = parseG(draft.gSmooth, base.gSmooth);
  const gStable = parseG(draft.gStable, base.gStable);
  const gFirm = parseG(draft.gFirm, base.gFirm);
  if (
    rateSmoothFpm === null ||
    rateStableFpm === null ||
    rateFirmFpm === null ||
    gSmooth === null ||
    gStable === null ||
    gFirm === null
  ) {
    return null;
  }
  const next: RatingThresholds = { rateSmoothFpm, rateStableFpm, rateFirmFpm, gSmooth, gStable, gFirm };
  return isValidRatingThresholds(next) ? next : null;
}

function Segmented<T extends string | number>({
  options,
  value,
  onChange,
  ariaLabel,
}: {
  options: Array<Option<T>>;
  value: T;
  onChange: (value: T) => void;
  ariaLabel: string;
}) {
  return (
    <div class="segmented" role="radiogroup" aria-label={ariaLabel}>
      {options.map((opt) => (
        <button
          type="button"
          key={String(opt.value)}
          role="radio"
          aria-checked={opt.value === value}
          class={`segmented-item${opt.value === value ? ' is-active' : ''}`}
          onClick={() => onChange(opt.value)}
        >
          {opt.label}
        </button>
      ))}
    </div>
  );
}

export function SettingsView({
  state,
  locale,
  onUpdatePrefs,
  onUpdateRatingThresholds,
  onUpdateMonitoring,
  onExport,
  onClearRequest,
  onClearConfirm,
  onClearCancel,
}: {
  state: PanelState;
  locale: Locale;
  onUpdatePrefs: (patch: Partial<Prefs>) => void;
  onUpdateRatingThresholds: (thresholds: RatingThresholds) => void;
  onUpdateMonitoring: (patch: Partial<MonitoringConfig>) => void;
  onExport: () => void;
  onClearRequest: () => void;
  onClearConfirm: () => void;
  onClearCancel: () => void;
}) {
  const prefs = state.prefs;
  const hasHistory = state.historyTotal > 0 || state.history.length > 0;
  const actionsDisabled = !state.connected;
  const { monitoringEnabled, diagnosticsEnabled, approachAglFt } = state.monitoring;
  const height = approachHeightInput(approachAglFt, prefs.units);
  const [heightDraft, setHeightDraft] = useState<string | null>(null);
  const heightFt = parseApproachHeight(heightDraft ?? height, prefs.units);
  const heightDirty = heightDraft !== null && heightDraft !== height;
  useEffect(() => setHeightDraft(null), [approachAglFt, prefs.units]);
  const [draft, setDraft] = useState<ThresholdDraft>(() =>
    toDraft(state.ratingThresholds, prefs.units),
  );
  const [draftDirty, setDraftDirty] = useState(false);
  const [draftInvalid, setDraftInvalid] = useState(false);

  useEffect(() => {
    setDraft(toDraft(state.ratingThresholds, prefs.units));
    setDraftDirty(false);
    setDraftInvalid(false);
  }, [state.ratingThresholds.rateSmoothFpm, state.ratingThresholds.rateStableFpm,
    state.ratingThresholds.rateFirmFpm, state.ratingThresholds.gSmooth,
    state.ratingThresholds.gStable, state.ratingThresholds.gFirm, prefs.units]);

  const updateField = (key: DraftKey, value: string) => {
    setDraft({ ...draft, [key]: value });
    setDraftDirty(true);
    setDraftInvalid(false);
  };

  const applyThresholds = () => {
    const next = parseDraft(draft, prefs.units, state.ratingThresholds);
    if (!next) {
      setDraftInvalid(true);
      return;
    }
    setDraftInvalid(false);
    setDraftDirty(false);
    onUpdateRatingThresholds(next);
  };

  const resetThresholds = () => {
    const def: RatingThresholds = { ...DEFAULT_RATING_THRESHOLDS };
    setDraft(toDraft(def, prefs.units));
    setDraftInvalid(false);
    setDraftDirty(false);
    onUpdateRatingThresholds(def);
  };

  const rows: Array<{
    rating: Rating;
    labelKey: 'rating.smooth' | 'rating.stable' | 'rating.firm';
    rateKey: DraftKey;
    gKey: DraftKey;
  }> = [
    { rating: 'smooth', labelKey: 'rating.smooth', rateKey: 'rateSmooth', gKey: 'gSmooth' },
    { rating: 'stable', labelKey: 'rating.stable', rateKey: 'rateStable', gKey: 'gStable' },
    { rating: 'firm', labelKey: 'rating.firm', rateKey: 'rateFirm', gKey: 'gFirm' },
  ];

  return (
    <div class="settings-pane">
      <section class="settings-section monitor-section">
        <div class="setting-row">
          <label class="setting-label" for="la-monitor">{t(locale, 'settings.monitor')}</label>
          <button id="la-monitor" type="button" role="switch" aria-checked={monitoringEnabled}
            aria-label={t(locale, 'settings.monitor')} class={`toggle${monitoringEnabled ? ' is-on' : ''}`}
            disabled={actionsDisabled} onClick={() => onUpdateMonitoring({ monitoringEnabled: !monitoringEnabled })}>
            <span class="toggle-knob" />
          </button>
        </div>
        <p class="settings-hint">{t(locale, 'settings.monitorHint')}</p>
        <div class="setting-row approach-height">
          <label class="setting-label" for="la-approach-height">{t(locale, 'settings.approachHeight')}</label>
          <div class="approach-field">
            <input id="la-approach-height" type="text" inputMode="decimal" class="threshold-input"
              value={heightDraft ?? height} aria-invalid={heightDirty && heightFt === null}
              onInput={(e) => setHeightDraft(e.currentTarget.value)} />
            <span class="threshold-unit">{distanceUnit(prefs.units)}</span>
            <button type="button" class="btn btn-primary" disabled={actionsDisabled || !heightDirty || heightFt === null}
              onClick={() => { if (heightFt !== null) onUpdateMonitoring({ approachAglFt: heightFt }); }}>
              {t(locale, 'settings.ratingApply')}
            </button>
          </div>
        </div>
        {heightDirty && heightFt === null ? (
          <p class="settings-error" role="alert">{t(locale, 'settings.approachInvalid', {
            min: approachHeightInput(50, prefs.units), max: approachHeightInput(10000, prefs.units), unit: distanceUnit(prefs.units),
          })}</p>
        ) : null}
        <p class="settings-hint">{t(locale, 'settings.approachHint')}</p>
        <div class="setting-row diagnostics-setting">
          <label class="setting-label" for="la-diagnostics">{t(locale, 'settings.diagPath')}</label>
          <button id="la-diagnostics" type="button" role="switch" aria-checked={diagnosticsEnabled}
            aria-label={t(locale, 'settings.diagPath')} class={`toggle${diagnosticsEnabled ? ' is-on' : ''}`}
            disabled={actionsDisabled} onClick={() => onUpdateMonitoring({ diagnosticsEnabled: !diagnosticsEnabled })}>
            <span class="toggle-knob" />
          </button>
        </div>
        <p class="settings-hint">{t(locale, 'settings.diagHint')}</p>
      </section>
      <section class="settings-section">
        <h3 class="section-title">{t(locale, 'settings.unitsSection')}</h3>
        <Segmented<UnitSystem>
          ariaLabel={t(locale, 'settings.unitsSection')}
          value={prefs.units}
          onChange={(value) => onUpdatePrefs({ units: value })}
          options={[
            { value: 'aviation', label: t(locale, 'settings.unitsAviation') },
            { value: 'metric', label: t(locale, 'settings.unitsMetric') },
          ]}
        />
        <p class="settings-hint">
          {prefs.units === 'metric'
            ? t(locale, 'settings.unitsMetricHint')
            : t(locale, 'settings.unitsAviationHint')}
        </p>
      </section>

      <section class="settings-section">
        <h3 class="section-title">{t(locale, 'settings.languageSection')}</h3>
        <Segmented<LanguagePref>
          ariaLabel={t(locale, 'settings.languageSection')}
          value={prefs.language}
          onChange={(value) => onUpdatePrefs({ language: value })}
          options={[
            { value: 'auto', label: t(locale, 'settings.languageAuto') },
            { value: 'zh-CN', label: t(locale, 'settings.languageZh') },
            { value: 'en', label: t(locale, 'settings.languageEn') },
          ]}
        />
      </section>

      <section class="settings-section">
        <h3 class="section-title">{t(locale, 'settings.ratingSection')}</h3>
        <p class="settings-hint">{t(locale, 'settings.ratingHint')}</p>
        <div class="threshold-table">
          <div class="threshold-head">
            <span class="threshold-col-rating">{t(locale, 'settings.ratingLabel')}</span>
            <span class="threshold-col-value">{t(locale, 'settings.ratingRate')}</span>
            <span class="threshold-col-value">{t(locale, 'settings.ratingG')}</span>
          </div>
          {rows.map((row) => (
            <div class="threshold-row" key={row.rating}>
              <div class="threshold-col-rating">
                <RatingChip rating={ratingView(row.rating, locale)} size="sm" />
              </div>
              <div class="threshold-col-value">
                <input
                  type="text"
                  class="threshold-input"
                  inputMode="decimal"
                  value={draft[row.rateKey]}
                  aria-label={`${t(locale, row.labelKey)} ${t(locale, 'settings.ratingRate')}`}
                  onInput={(e) => updateField(row.rateKey, (e.currentTarget as HTMLInputElement).value)}
                />
                <span class="threshold-unit">{rateUnit(prefs.units)}</span>
              </div>
              <div class="threshold-col-value">
                <input
                  type="text"
                  class="threshold-input"
                  inputMode="decimal"
                  value={draft[row.gKey]}
                  aria-label={`${t(locale, row.labelKey)} ${t(locale, 'settings.ratingG')}`}
                  onInput={(e) => updateField(row.gKey, (e.currentTarget as HTMLInputElement).value)}
                />
                <span class="threshold-unit">G</span>
              </div>
            </div>
          ))}
          <div class="threshold-row threshold-row-hard">
            <div class="threshold-col-rating">
              <RatingChip rating={ratingView('hard', locale)} size="sm" />
            </div>
            <div class="threshold-col-value">
              <span class="threshold-auto-value">{`> ${draft.rateFirm}`}</span>
              <span class="threshold-unit">{rateUnit(prefs.units)}</span>
            </div>
            <div class="threshold-col-value">
              <span class="threshold-auto-value">{`> ${draft.gFirm}`}</span>
              <span class="threshold-unit">G</span>
            </div>
          </div>
        </div>
        {draftInvalid ? (
          <p class="settings-error" role="alert">{t(locale, 'settings.ratingInvalid')}</p>
        ) : null}
        <div class="settings-actions">
          <button
            type="button"
            class="btn btn-primary"
            disabled={actionsDisabled || !draftDirty}
            onClick={applyThresholds}
          >
            {t(locale, 'settings.ratingApply')}
          </button>
          <button
            type="button"
            class="btn btn-secondary"
            disabled={actionsDisabled}
            onClick={resetThresholds}
          >
            {t(locale, 'settings.ratingReset')}
          </button>
        </div>
      </section>

      <section class="settings-section">
        <h3 class="section-title">{t(locale, 'settings.dataSection')}</h3>
        <div class="data-path">
          <span class="data-path-label">{t(locale, 'settings.dataPath')}</span>
          <code class="data-path-value">{'\\work\\landings.jsonl'}</code>
        </div>
        <div class="data-path">
          <span class="data-path-label">{t(locale, 'settings.diagPath')}</span>
          <code class="data-path-value">{'\\work\\la-diagnostics.log'}</code>
        </div>
        <div class="data-path">
          <span class="data-path-label">{t(locale, 'settings.configPath')}</span>
          <code class="data-path-value">{'\\work\\la-config.json'}</code>
        </div>
        <p class="settings-hint">{t(locale, 'settings.dataRetention')}</p>
        <div class="settings-actions">
          <button
            type="button"
            class="btn btn-secondary"
            disabled={actionsDisabled || state.exporting}
            onClick={onExport}
          >
            <DownloadIcon size={15} />
            <span>{state.exporting ? t(locale, 'settings.exporting') : t(locale, 'settings.export')}</span>
          </button>
          <button
            type="button"
            class="btn btn-danger-ghost"
            disabled={actionsDisabled || !hasHistory || state.clearing || !!state.deletingId}
            onClick={onClearRequest}
          >
            {t(locale, 'settings.clear')}
          </button>
        </div>

        {state.clearConfirm ? (
          <div class="confirm-box" role="alertdialog" aria-label={t(locale, 'settings.clearConfirm')}>
            <div class="confirm-text">{t(locale, 'settings.clearConfirm')}</div>
            <div class="confirm-actions">
              <button type="button" class="btn btn-danger" onClick={onClearConfirm}>
                {t(locale, 'settings.clearYes')}
              </button>
              <button type="button" class="btn btn-secondary" onClick={onClearCancel}>
                {t(locale, 'settings.clearNo')}
              </button>
            </div>
          </div>
        ) : null}
      </section>

      <section class="settings-section about-section">
        <h3 class="section-title">{t(locale, 'settings.aboutSection')}</h3>
        <div class="about-line">{t(locale, 'settings.aboutVersion', { version: '0.1.1' })}</div>
        <div class="about-line">{t(locale, 'settings.aboutLicense')}</div>
        <p class="settings-hint">{t(locale, 'settings.aboutNote')}</p>
      </section>
    </div>
  );
}
