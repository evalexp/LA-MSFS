import test from 'node:test';
import assert from 'node:assert/strict';
import { readdirSync, readFileSync, statSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

import { coordinateText, headingText, parseUtc, signedAngle, utcShort, utcTime } from '../src/shared/format';
import { MESSAGES, messageKeys, resolveLocale, t } from '../src/shared/i18n';
import { DEFAULT_PREFS, PREFS_KEY, loadPrefs, sanitizePrefs, savePrefs } from '../src/shared/prefs';
import {
  DEFAULT_MONITORING,
  isHistoryPage,
  isLandingRecord,
  isMonitoringConfig,
  parseLandingSnapshot,
  parsePayload,
  type LandingRecord,
  type LandingSummary,
  parseStatus,
} from '../src/shared/protocol';
import {
  altitudeText,
  approachHeightInput,
  parseApproachHeight,
  clamp,
  distanceText,
  gText,
  rateText,
  rateValue,
  sideOf,
  speedText,
  speedValue,
} from '../src/shared/units';
import { initialPanelState, panelReducer } from '../src/panel/state';
import {
  DEFAULT_RATING_THRESHOLDS,
  formatThresholdG,
  formatThresholdRate,
  isValidRatingThresholds,
  overallRatingValue,
  parseRatingConfigPayload,
  parseThresholdG,
  parseThresholdRate,
  sanitizeRatingThresholds,
} from '../src/shared/rating';
import {
  centerlineParts,
  currentStatusKey,
  formatApproach,
  formatHistoryRows,
  formatHistoryStats,
  formatResult,
  ratingView,
} from '../src/shared/viewModel';

function sampleRecord(): LandingRecord {
  return {
    schema: 1,
    id: '20260115T143218Z-0007',
    appVersion: '0.1.0',
    savedAtUtc: '2026-01-15T14:32:18Z',
    touchdownUtc: '2026-01-15T14:32:08Z',
    aircraft: { title: 'Airbus A320neo', atcModel: 'A20N', category: 'Airplane' },
    airport: { ident: 'ZSPD', name: 'Shanghai Pudong Intl' },
    runway: {
      designator: '34L',
      headingTrueDeg: 342,
      lengthFt: 12467,
      widthFt: 197,
      thresholdLatDeg: 31.1432,
      thresholdLonDeg: 121.8051,
      touchdown: {
        fromThresholdFt: 1024,
        centerlineOffsetFt: 4.2,
        percentAlong: 0.082,
        beforeThreshold: false,
        overrun: false,
      },
    },
    touchdown: {
      lat: 31.1432,
      lon: 121.8051,
      rateFpm: 184,
      rateSource: 'latch',
      peakG: 1.21,
      accelBodyYPeak: 0.37,
      iasKt: 148,
      gsKt: 151,
      pitchDeg: 4.2,
      bankDeg: 0.2,
      crabDeg: -0.4,
      headingTrueDeg: 356,
      trackTrueDeg: 356.4,
      wind: { fromTrueDeg: 356, speedKt: 12, headwindKt: 11.645, crosswindKt: 2.898 },
    },
    bounces: [],
    worst: { rateFpm: 184, peakG: 1.21, contactIndex: 0 },
    bounceCount: 0,
    rating: 'stable',
    simRate: 1,
  };
}

function sampleSummary(overrides: Partial<LandingSummary> = {}): LandingSummary {
  return {
    id: 'id-1',
    savedAtUtc: '2026-01-15T14:32:18Z',
    touchdownUtc: '2026-01-15T14:32:08Z',
    aircraftTitle: 'Airbus A320neo',
    aircraftModel: 'A20N',
    airportIdent: 'ZSPD',
    airportName: 'Shanghai Pudong Intl',
    runwayDesignator: '34L',
    rateFpm: 184,
    peakG: 1.21,
    worstRateFpm: 412,
    worstPeakG: 1.86,
    bounceCount: 0,
    rating: 'stable',
    ...overrides,
  };
}

test('units: aviation and metric conversions with signs', () => {
  assert.equal(rateValue(184, 'aviation'), '-184');
  assert.equal(rateText(184, 'aviation'), '-184 ft/min');
  assert.equal(rateValue(184, 'metric'), '-0.9');
  assert.equal(rateText(184, 'metric'), '-0.9 m/s');
  assert.equal(rateValue(0, 'aviation'), '0');
  assert.equal(rateValue(0, 'metric'), '0.0');
  assert.equal(rateValue(0.04, 'aviation'), '0');
  assert.equal(rateValue(0.04, 'metric'), '0.0');
  assert.equal(rateText(412, 'aviation'), '-412 ft/min');

  assert.equal(gText(1.21), '1.21 G');
  assert.equal(gText(1), '1.00 G');

  assert.equal(speedValue(148, 'aviation'), '148');
  assert.equal(speedText(148, 'aviation'), '148 kt');
  assert.equal(speedValue(148, 'metric'), '274');
  assert.equal(speedText(151, 'metric'), '280 km/h');

  assert.equal(altitudeText(320, 'aviation'), '320 ft');
  assert.equal(altitudeText(320, 'metric'), '98 m');

  assert.equal(distanceText(1024, 'aviation', 'threshold'), '1,024 ft');
  assert.equal(distanceText(1024, 'metric', 'threshold'), '312 m');
  assert.equal(distanceText(4.2, 'aviation', 'offset'), '4.2 ft');
  assert.equal(distanceText(4.2, 'metric', 'offset'), '1.3 m');

  assert.deepEqual(sideOf(-1), 'left');
  assert.deepEqual(sideOf(0.01), 'center');
  assert.deepEqual(sideOf(0.2), 'right');
  assert.equal(clamp(5, -1, 1), 1);
  assert.equal(clamp(-0.2, -1, 1), -0.2);
});

test('format: UTC, headings, signs and coordinates', () => {
  assert.deepEqual(parseUtc('2026-01-15T14:32:08Z'), {
    date: '2026-01-15',
    time: '14:32Z',
    hourMinute: '01-15 14:32Z',
  });
  assert.equal(utcTime('2026-01-15T14:32:08Z'), '14:32Z');
  assert.equal(utcShort('2026-01-15T14:32:08Z'), '01-15 14:32Z');
  assert.equal(utcTime('garbage'), '—');
  assert.equal(utcShort(null), '—');

  assert.equal(headingText(356), '356°');
  assert.equal(headingText(359.6), '000°');
  assert.equal(headingText(-10), '350°');
  assert.equal(signedAngle(4.2), '+4.2');
  assert.equal(signedAngle(-0.04), '0.0');
  assert.equal(signedAngle(-1.25), '-1.3');

  const coord = coordinateText(31.1432, 121.8051);
  assert.match(coord, /^31°08'36"N 121°48'18"E$/);
});

test('i18n: every key exists in both locales and interpolation works', () => {
  const enKeys = messageKeys().sort();
  const zhKeys = Object.keys(MESSAGES['zh-CN']).sort();
  assert.deepEqual(zhKeys, enKeys);
  for (const key of enKeys) {
    assert.ok(MESSAGES.en[key].length > 0, `empty en ${key}`);
    assert.ok(MESSAGES['zh-CN'][key].length > 0, `empty zh ${key}`);
  }
  assert.equal(t('zh-CN', 'rating.smooth'), '丝滑');
  assert.equal(t('en', 'rating.firm'), 'Firm');
  assert.equal(t('zh-CN', 'landing.bounceLine', { count: 2, rate: '-412 ft/min', g: '1.86' }), '弹跳 2 次 · 最重接地 -412 ft/min / 1.86');
  assert.equal(t('en', 'landing.contactTime', { index: 2, seconds: '1.6' }), 'Contact 2 · +1.6s');

  assert.equal(resolveLocale('auto', 'zh-CN'), 'zh-CN');
  assert.equal(resolveLocale('auto', 'en-GB'), 'en');
  assert.equal(resolveLocale('auto', 'zh-TW'), 'zh-CN');
  assert.equal(resolveLocale('en', 'zh-CN'), 'en');
  assert.equal(resolveLocale('zh-CN', 'en-US'), 'zh-CN');
});

test('prefs: sanitize invalid data and defaults', () => {
  assert.deepEqual(sanitizePrefs(null), DEFAULT_PREFS);
  assert.deepEqual(sanitizePrefs('nope'), DEFAULT_PREFS);
  assert.deepEqual(sanitizePrefs({ units: 'furlong', language: 'fr' }), DEFAULT_PREFS);
  assert.deepEqual(sanitizePrefs({ units: 'metric', language: 'zh-CN' }), {
    units: 'metric',
    language: 'zh-CN',
  });
  assert.equal(PREFS_KEY, 'la.prefs.v1');
});

test('prefs: persist through simulator dataStorage with localStorage fallback', () => {
  const g = globalThis as Record<string, unknown>;
  const prevGet = g.GetStoredData;
  const prevSet = g.SetStoredData;
  const prevWindow = g.window;
  const data = new Map<string, string>();
  const local = new Map<string, string>();
  let ready = true;
  g.GetStoredData = (key: string) => (ready ? (data.has(key) ? data.get(key) : null) : null);
  g.SetStoredData = (key: string, value: string) => {
    if (!ready) return null;
    data.set(key, value);
    return true;
  };
  g.window = {
    localStorage: {
      getItem: (key: string) => (local.has(key) ? local.get(key) : null),
      setItem: (key: string, value: string) => {
        local.set(key, value);
      },
    },
  };
  try {
    savePrefs({ units: 'metric', language: 'zh-CN' });
    assert.equal(data.get(PREFS_KEY), JSON.stringify({ units: 'metric', language: 'zh-CN' }));
    assert.deepEqual(loadPrefs(), { units: 'metric', language: 'zh-CN' });

    // Before dataStorageReady, GetStoredData returns null: fall back to
    // localStorage instead of dropping the saved preferences.
    ready = false;
    savePrefs({ units: 'aviation', language: 'en' });
    assert.deepEqual(loadPrefs(), { units: 'aviation', language: 'en' });

    // dataStorage is authoritative once available again.
    ready = true;
    assert.deepEqual(loadPrefs(), { units: 'metric', language: 'zh-CN' });
  } finally {
    if (prevGet === undefined) delete g.GetStoredData;
    else g.GetStoredData = prevGet;
    if (prevSet === undefined) delete g.SetStoredData;
    else g.SetStoredData = prevSet;
    if (prevWindow === undefined) delete g.window;
    else g.window = prevWindow;
  }
});

test('rating thresholds: validation, custom ratings and unit round-trips', () => {
  assert.equal(isValidRatingThresholds(DEFAULT_RATING_THRESHOLDS), true);
  assert.equal(isValidRatingThresholds({ ...DEFAULT_RATING_THRESHOLDS, rateStableFpm: 100 }), false);
  assert.equal(isValidRatingThresholds({ ...DEFAULT_RATING_THRESHOLDS, gFirm: 1.2 }), false);
  assert.equal(sanitizeRatingThresholds(DEFAULT_RATING_THRESHOLDS)?.rateFirmFpm, 600);
  assert.equal(sanitizeRatingThresholds({ rateSmoothFpm: 120 }), null);

  const payload = parseRatingConfigPayload({ rating: { ...DEFAULT_RATING_THRESHOLDS } });
  assert.deepEqual(payload, DEFAULT_RATING_THRESHOLDS);

  const custom = {
    rateSmoothFpm: 80,
    rateStableFpm: 200,
    rateFirmFpm: 400,
    gSmooth: 1.1,
    gStable: 1.3,
    gFirm: 1.6,
  };
  assert.equal(overallRatingValue(90, 1.05, custom), 'stable');
  assert.equal(overallRatingValue(90, 1.7, custom), 'hard');
  assert.equal(overallRatingValue(450, 1.05, custom), 'hard');
  assert.equal(overallRatingValue(50, 1.05, custom), 'smooth');

  assert.equal(formatThresholdRate(120, 'aviation'), '120');
  assert.equal(parseThresholdRate('120', 'aviation'), 120);
  assert.equal(formatThresholdRate(300, 'metric'), '1.524');
  assert.equal(parseThresholdRate('1.524', 'metric'), 300);
  assert.equal(parseThresholdRate('0', 'aviation'), null);
  assert.equal(formatThresholdG(1.5), '1.50');
  assert.equal(parseThresholdG('1.75'), 1.75);
  assert.equal(parseThresholdG('abc'), null);
});

test('protocol guards and payload parsing', () => {
  assert.deepEqual(parsePayload('{"a":1}'), { a: 1 });
  assert.deepEqual(parsePayload('{"a":1}\0\0'), { a: 1 });
  assert.deepEqual(parsePayload({ a: 1 }), { a: 1 });
  assert.equal(parsePayload('not json'), null);
  assert.equal(parsePayload('not json\0'), null);
  assert.equal(parsePayload(42), null);
  assert.equal(isLandingRecord(sampleRecord()), true);
  assert.equal(isLandingRecord({ id: 'x' }), false);
  assert.equal(isHistoryPage({ offset: 0, total: 0, items: [] }), true);
  assert.equal(isHistoryPage({ offset: 0 }), false);
});

test('formatResult: Chinese metric view of a standard landing', () => {
  const rec = sampleRecord();
  const view = formatResult(rec, { ...DEFAULT_PREFS, units: 'metric' }, 'zh-CN', 'final');
  assert.equal(view.airportIdent, 'ZSPD');
  assert.equal(view.airportName, 'Shanghai Pudong Intl');
  assert.equal(view.runwayLabel, 'RWY 34L');
  assert.equal(view.aircraft, 'Airbus A320neo');
  assert.equal(view.time, '14:32Z');
  assert.equal(view.rateValue, '-0.9');
  assert.equal(view.rateUnit, 'm/s');
  assert.equal(view.gValue, '1.21');
  assert.deepEqual(view.rating, { key: 'stable', label: '平稳', tone: 'accent' });
  assert.equal(view.statusLine, '已保存 · 14:32Z');
  assert.equal(view.bounceHeadline, null);
  assert.equal(view.bounces.length, 0);
  assert.equal(view.coordinates, null);

  const byKey = Object.fromEntries(view.metrics.map((m) => [m.key, m]));
  assert.equal(byKey.speeds.value, '274 / 280 km/h');
  assert.equal(byKey.wind.value, '356° · 22 km/h');
  assert.equal(byKey.wind.sub, '顶风 22 km/h\n右侧风 5 km/h');
  assert.equal(byKey.sideslip.value, '—'); // Older records have only the crab angle.
  assert.equal(byKey.crab.value, '左 0.4°');
  assert.equal(byKey.bank.value, '右 0.2°');
  assert.equal(byKey.pitch.value, '+4.2°');
  assert.equal(byKey.centerline.value, '右侧 1.3 m');
  assert.equal(byKey.bounces.value, '0 次');

  assert.ok(view.runway);
  assert.equal(view.runway.caption, '距入口 312 m · 占跑道 8.2%');
  assert.equal(view.runway.gauge.side, 'right');
  assert.equal(view.runway.gauge.text, '右侧 1.3 m');
  assert.equal(view.runway.gauge.clamped, false);
  assert.equal(view.runway.gauge.position, 4.2 / (10 / 0.3048));
});

test('formatResult: Chinese aviation view uses feet and knots', () => {
  const view = formatResult(sampleRecord(), { ...DEFAULT_PREFS, language: 'zh-CN' }, 'zh-CN', 'final');
  assert.equal(view.rateValue, '-184');
  assert.equal(view.rateUnit, 'ft/min');
  const byKey = Object.fromEntries(view.metrics.map((m) => [m.key, m]));
  assert.equal(byKey.speeds.value, '148 / 151 kt');
  assert.equal(byKey.wind.value, '356° · 12 kt');
  assert.equal(byKey.wind.sub, '顶风 12 kt\n右侧风 3 kt');
  assert.equal(byKey.centerline.value, '右侧 4.2 ft');
  assert.ok(view.runway);
  assert.equal(view.runway.caption, '距入口 1,024 ft · 占跑道 8.2%');
  assert.equal(view.runway.gauge.text, '右侧 4.2 ft');
  assert.equal(view.runway.gauge.position, 4.2 / 30);
});

test('formatResult: English metric view and provisional status', () => {
  const rec = sampleRecord();
  const prefs = { ...DEFAULT_PREFS, units: 'metric' as const, language: 'en' as const };
  const view = formatResult(rec, prefs, 'en', 'provisional');
  assert.equal(view.rateValue, '-0.9');
  assert.equal(view.rateUnit, 'm/s');
  assert.equal(view.rating.label, 'Stable');
  assert.equal(view.statusLine, 'Recording · rollout in progress');
  assert.equal(view.time, '14:32Z');

  const byKey = Object.fromEntries(view.metrics.map((m) => [m.key, m]));
  assert.equal(byKey.speeds.value, '274 / 280 km/h');
  assert.equal(byKey.wind.value, '356° · 22 km/h');
  assert.equal(byKey.wind.sub, 'Headwind 22 km/h\nCrosswind R 5 km/h');
  assert.equal(byKey.crab.value, 'L 0.4°');
  assert.equal(byKey.centerline.value, 'Right 1.3 m');
  assert.equal(byKey.bounces.value, '0');

  assert.ok(view.runway);
  assert.equal(view.runway.caption, 'Threshold +312 m · 8.2% along');
  assert.equal(view.runway.gauge.position, 4.2 / (10 / 0.3048));
  assert.match(view.runway.gauge.label, /±10 m/);
});

test('formatResult: centerline variants, clamping and threshold/overrun captions', () => {
  const zhPrefs = { ...DEFAULT_PREFS, units: 'metric' as const, language: 'zh-CN' as const };
  const englishMetric = { ...DEFAULT_PREFS, units: 'metric' as const, language: 'en' as const };

  const left = sampleRecord();
  left.runway!.touchdown.centerlineOffsetFt = -20; // -6.1 m
  const vLeft = formatResult(left, zhPrefs, 'zh-CN');
  assert.equal(vLeft.metrics.find((m) => m.key === 'centerline')!.value, '左侧 6.1 m');
  assert.equal(vLeft.runway!.gauge.side, 'left');
  assert.equal(vLeft.runway!.gauge.text, '左侧 6.1 m');
  assert.ok(Math.abs(vLeft.runway!.gauge.position - (-20 / (10 / 0.3048))) < 1e-9);

  const center = sampleRecord();
  center.runway!.touchdown.centerlineOffsetFt = 0.03;
  const vCenter = formatResult(center, zhPrefs, 'zh-CN');
  assert.equal(vCenter.metrics.find((m) => m.key === 'centerline')!.value, '中心线上');
  assert.equal(vCenter.runway!.gauge.side, 'center');

  const far = sampleRecord();
  far.runway!.touchdown.centerlineOffsetFt = 80; // 24.4 m, beyond the 10 m gauge
  const vFar = formatResult(far, englishMetric, 'en');
  assert.equal(vFar.runway!.gauge.clamped, true);
  assert.equal(vFar.runway!.gauge.position, 1);
  assert.equal(vFar.runway!.gauge.text, 'Right 24.4 m');

  const before = sampleRecord();
  before.runway!.touchdown.beforeThreshold = true;
  before.runway!.touchdown.fromThresholdFt = -60;
  const vBefore = formatResult(before, zhPrefs, 'zh-CN');
  assert.equal(vBefore.runway!.caption, '入口前 18 m');

  const overrun = sampleRecord();
  overrun.runway!.touchdown.overrun = true;
  overrun.runway!.touchdown.fromThresholdFt = 12467 + 150;
  const vOverrun = formatResult(overrun, englishMetric, 'en');
  assert.equal(vOverrun.runway!.caption, 'Overrun by 46 m');
  assert.equal(vOverrun.runway!.gauge.position >= -1 && vOverrun.runway!.gauge.position <= 1, true);
});

test('formatResult: no runway keeps coordinates and hides wind components', () => {
  const rec = sampleRecord();
  rec.runway = null;
  rec.airport = null;
  rec.touchdown.wind = { fromTrueDeg: 270, speedKt: 8, headwindKt: null, crosswindKt: null };
  const view = formatResult(rec, DEFAULT_PREFS, 'zh-CN');
  assert.equal(view.runway, null);
  assert.match(view.coordinates ?? '', /^31°08'36"N 121°48'18"E$/);
  const byKey = Object.fromEntries(view.metrics.map((m) => [m.key, m]));
  assert.equal(byKey.centerline.value, '—');
  assert.equal(byKey.wind.value, '270° · 8 kt');
  assert.equal(byKey.wind.sub, undefined);

  const calm = sampleRecord();
  calm.touchdown.wind = { fromTrueDeg: 0, speedKt: 0.2, headwindKt: 0, crosswindKt: 0 };
  calm.runway = null;
  const vCalm = formatResult(calm, DEFAULT_PREFS, 'en');
  assert.equal(vCalm.metrics.find((m) => m.key === 'wind')!.value, 'Calm');
});

test('formatResult: bounces, worst contact and centerline offsets', () => {
  const rec = sampleRecord();
  rec.bounces = [
    { tSec: 1.6, airBeforeSec: 0.5, rateFpm: 412, rateSource: 'latch', peakG: 1.86, centerlineOffsetFt: 10 },
    { tSec: 4.2, airBeforeSec: 0.4, rateFpm: 300, rateSource: 'vs_fallback', peakG: 1.5, centerlineOffsetFt: null },
  ];
  rec.bounceCount = 2;
  rec.worst = { rateFpm: 412, peakG: 1.86, contactIndex: 1 };

  const zh = formatResult(rec, DEFAULT_PREFS, 'zh-CN');
  assert.equal(zh.bounceHeadline, '弹跳 2 次 · 最重接地 -412 ft/min / 1.86');
  assert.equal(zh.metrics.find((m) => m.key === 'bounces')!.value, '2 次');
  assert.equal(zh.bounces.length, 2);
  assert.equal(zh.bounces[0].title, '第 2 次接地 · +1.6s');
  assert.equal(zh.bounces[0].rate, '-412 ft/min');
  assert.equal(zh.bounces[0].g, '1.86 G');
  assert.equal(zh.bounces[0].centerline, '中线右 10.0 ft');
  assert.equal(zh.bounces[1].centerline, null);
  assert.equal(zh.bounces[1].title, '第 3 次接地 · +4.2s');

  const en = formatResult(rec, { ...DEFAULT_PREFS, language: 'en' }, 'en');
  assert.equal(en.bounceHeadline, '2 bounces · worst contact -412 ft/min / 1.86');
  assert.equal(en.bounces[0].centerline, 'CL right 10.0 ft');

  const oneline = sampleRecord();
  oneline.bounces = [{ tSec: 1, airBeforeSec: 0.5, rateFpm: 200, rateSource: 'latch', peakG: 1.3, centerlineOffsetFt: 0 }];
  oneline.bounceCount = 1;
  oneline.worst = { rateFpm: 200, peakG: 1.3, contactIndex: 1 };
  const enOne = formatResult(oneline, { ...DEFAULT_PREFS, language: 'en' }, 'en');
  assert.equal(enOne.bounceHeadline, '1 bounces · worst contact -200 ft/min / 1.30');
  assert.equal(enOne.bounces[0].centerline, 'On centerline');
});

test('history rows, stats and ratings', () => {
  const prefsZh = { ...DEFAULT_PREFS, language: 'zh-CN' as const };
  const rows = formatHistoryRows(
    [
      sampleSummary(),
      sampleSummary({
        id: 'id-2',
        aircraftTitle: 'Boeing 737-800',
        airportIdent: '',
        runwayDesignator: '',
        rateFpm: 412,
        peakG: 1.86,
        bounceCount: 2,
        rating: 'firm',
      }),
      sampleSummary({
        id: 'id-3',
        aircraftTitle: '',
        aircraftModel: 'C172',
        airportIdent: 'ZBAA',
        runwayDesignator: '01',
        bounceCount: 1,
        rating: 'hard',
      }),
    ],
    prefsZh,
    'zh-CN',
  );
  assert.equal(rows[0].when, '01-15 14:32Z');
  assert.equal(rows[0].place, 'ZSPD · RWY 34L');
  assert.equal(rows[0].aircraft, 'Airbus A320neo');
  assert.equal(rows[0].rate, '-184 ft/min');
  assert.equal(rows[0].g, '1.21 G');
  assert.equal(rows[0].bounces, '0 次弹跳');
  assert.equal(rows[0].rating.label, '平稳');
  assert.equal(rows[1].place, '跑道未匹配');
  assert.equal(rows[1].bounces, '2 次弹跳');
  assert.deepEqual(rows[1].rating, { key: 'firm', label: '偏重', tone: 'warn' });
  assert.equal(rows[2].aircraft, 'C172');
  assert.equal(rows[2].bounces, '1 次弹跳');
  assert.equal(rows[2].rating.label, '重着陆');

  const rowsEn = formatHistoryRows(
    [sampleSummary({ bounceCount: 1, rating: 'smooth', rateFpm: 90, peakG: 1.1 })],
    { ...DEFAULT_PREFS, language: 'en' },
    'en',
  );
  assert.equal(rowsEn[0].bounces, '1 bounce');
  assert.equal(rowsEn[0].rating.label, 'Smooth');
  assert.equal(formatHistoryRows([sampleSummary({ bounceCount: 2 })], { ...DEFAULT_PREFS, language: 'en' }, 'en')[0].bounces, '2 bounces');

  assert.equal(formatHistoryStats({ count: 0, avgRateFpm: 0, avgPeakG: 0 }, prefsZh, 'zh-CN'), null);
  assert.equal(
    formatHistoryStats({ count: 23, avgRateFpm: 172.4, avgPeakG: 1.24 }, prefsZh, 'zh-CN'),
    '共 23 次 · 平均 -172 ft/min · 平均峰值 1.24 G',
  );
  assert.equal(
    formatHistoryStats({ count: 23, avgRateFpm: 172.4, avgPeakG: 1.24 }, { ...DEFAULT_PREFS, language: 'en' }, 'en'),
    '23 landings · avg -172 ft/min · avg peak 1.24 G',
  );

  assert.deepEqual(ratingView('smooth', 'en'), { key: 'smooth', label: 'Smooth', tone: 'good' });
  assert.deepEqual(ratingView('hard', 'zh-CN'), { key: 'hard', label: '重着陆', tone: 'bad' });
});

test('approach height: valid AGL range, unit conversions and independent switches', () => {
  assert.equal(approachHeightInput(1500, 'metric'), '457.2');
  assert.equal(parseApproachHeight('457.2', 'metric'), 1500);
  assert.equal(parseApproachHeight('15.24', 'metric'), 50);
  assert.equal(parseApproachHeight('3048', 'metric'), 10000);
  for (const value of ['', 'NaN', '0', '-5', '49.99', '10001', '1,500', '1e3']) {
    assert.equal(parseApproachHeight(value, 'aviation'), null);
  }
  assert.equal(isMonitoringConfig(DEFAULT_MONITORING), true);
  assert.equal(isMonitoringConfig({ ...DEFAULT_MONITORING, diagnosticsEnabled: 1 }), false);
  assert.equal(isMonitoringConfig({ ...DEFAULT_MONITORING, approachAglFt: Infinity }), false);
  let state = initialPanelState(DEFAULT_PREFS);
  assert.equal(state.monitoring.diagnosticsEnabled, false);
  assert.equal(state.monitoring.monitoringEnabled, true);
  state = panelReducer(state, { type: 'status', status: { state: 'approach' } });
  state = panelReducer(state, { type: 'config', thresholds: DEFAULT_RATING_THRESHOLDS,
    monitoring: { monitoringEnabled: false, diagnosticsEnabled: true, approachAglFt: 750 } });
  assert.equal(state.status.state, 'idle');
  assert.equal(state.monitoring.diagnosticsEnabled, true);
  assert.equal(state.monitoring.approachAglFt, 750);
  assert.equal(state.approachSample, null);
  assert.equal(panelReducer(state, { type: 'status', status: { state: 'approach', aglFt: 100 } }), state);
});

test('history deletion waits for confirmation from WASM and keeps unrelated rows and stats', () => {
  const rec = sampleRecord();
  let state = initialPanelState(DEFAULT_PREFS);
  state = panelReducer(state, { type: 'landing_final', record: { ...rec, id: 'older' } });
  state = panelReducer(state, { type: 'landing_final', record: rec });
  state = panelReducer(state, { type: 'history_expand_request', id: rec.id });
  state = panelReducer(state, { type: 'delete_start', id: rec.id });
  assert.equal(state.history.length, 2);
  state = panelReducer(state, { type: 'error', payload: { code: 'delete_failed' } });
  assert.equal(state.deletingId, null);
  assert.equal(state.history.length, 2);
  assert.equal(state.notice?.key, 'error.deleteFailed');
  state = panelReducer(state, { type: 'delete_start', id: rec.id });
  const stats = { count: 1, avgRateFpm: 180, avgPeakG: 1.12 };
  state = panelReducer(state, { type: 'deleted', id: rec.id, stats });
  state = panelReducer(state, { type: 'landing_detail', record: rec });
  assert.equal(state.historyExpandedId, null);
  assert.equal(state.viewRecord, null);
  assert.equal(state.lastFinal, null);
  assert.equal(state.historyTotal, 1);
  assert.deepEqual(state.historyStats, stats);
  assert.deepEqual(state.history.map((s) => s.id), ['older']);
});

test('approach reuses landing metric rows and separates sideslip from crab across north', () => {
  const status = parseStatus({ state: 'approach', aglFt: 320, vsFpm: 720, iasKt: 142, gsKt: 137,
    windFromTrueDeg: 89, windSpeedKt: 10, gForce: 1.04, headingTrueDeg: 2, trackTrueDeg: 359,
    pitchDeg: 3, bankDeg: -2.4, sideslipDeg: -0.2 });
  assert.ok(status);
  const view = formatApproach(status, DEFAULT_PREFS, 'zh-CN');
  assert.ok(view);
  assert.equal(view.agl, '320');
  assert.equal(view.rateValue, '-720');
  assert.equal(view.gValue, '1.04');
  const byKey = Object.fromEntries(view.metrics.map((m) => [m.key, m]));
  assert.equal(byKey.speeds.value, '142 / 137 kt');
  assert.equal(byKey.wind.sub, '右侧风 10 kt');
  assert.equal(byKey.crab.value, '右 3.0°');
  assert.equal(byKey.sideslip.value, '-0.2°');
  assert.equal(byKey.pitch.value, '+3.0°');
  assert.equal(byKey.bank.value, '左 2.4°');
  const record = sampleRecord();
  record.touchdown.sideslipDeg = 1.3;
  const result = formatResult(record, DEFAULT_PREFS, 'zh-CN');
  assert.equal(result.metrics.find(m => m.key === 'sideslip')?.value, '+1.3°');
  assert.deepEqual(view.metrics.map(m => m.key), result.metrics.slice(0, view.metrics.length).map(m => m.key));
  const metric = formatApproach({ ...status, vsFpm: -150 }, { ...DEFAULT_PREFS, units: 'metric' }, 'en');
  assert.equal(metric?.rateValue, '+0.8');
  assert.equal(metric?.agl, '98');
  assert.equal(metric?.metrics[0].value, '263 / 254 km/h');
  assert.equal(formatApproach({ state: 'idle' }, DEFAULT_PREFS, 'zh-CN'), null);
  const missing = parseStatus({ state: 'approach', aglFt: -3, sideslipDeg: NaN, gsKt: 'invalid' });
  assert.deepEqual(missing, { state: 'approach', aglFt: -3 });
  assert.equal(formatApproach(missing!, DEFAULT_PREFS, 'en')?.agl, '0');
  assert.equal(formatApproach(missing!, DEFAULT_PREFS, 'en')?.windAngle, null);
});

test('approach wind uses track, not heading, and omits components without a track', () => {
  const sample = { state: 'approach' as const, headingTrueDeg: 270, windFromTrueDeg: 225, windSpeedKt: 14 };
  const wind = (trackTrueDeg?: number) => formatApproach({ ...sample, trackTrueDeg }, DEFAULT_PREFS, 'en')!;
  assert.equal(wind().metrics[1].sub, undefined);
  assert.equal(wind().windAngle, null);
  assert.equal(wind().crab, null);
  assert.equal(wind(0).metrics[1].sub, 'Tailwind 10 kt\nCrosswind L 10 kt');
  assert.equal(wind(0).crab, -90);
  const calm = formatApproach({ ...sample, trackTrueDeg: 0, windSpeedKt: 0 }, DEFAULT_PREFS, 'en');
  assert.equal(calm?.windAngle, null);
  assert.equal(calm?.metrics[1].value, 'Calm');
});

test('approach holds until the contact update and clears on go-around without switching tabs', () => {
  let state = initialPanelState(DEFAULT_PREFS);
  const status = { state: 'approach' as const, aglFt: 320, vsFpm: 720 };
  state = panelReducer(state, { type: 'status', status });
  state = panelReducer(state, { type: 'status', status: { state: 'idle' } });
  assert.equal(state.approachSample, null);
  state = panelReducer(state, { type: 'tab', tab: 'settings' });
  state = panelReducer(state, { type: 'status', status });
  state = panelReducer(state, { type: 'status', status: { state: 'touchdown' } });
  assert.equal(state.approachSample, status);
  state = panelReducer(state, { type: 'landing_live', record: sampleRecord() });
  assert.equal(state.approachSample, null);
  assert.equal(state.viewStage, 'provisional');
  assert.equal(state.tab, 'settings');
});

test('a late panel restores the current landing without touching history or changing tabs', () => {
  const record = sampleRecord();
  const live = { ...record, stage: 'provisional' as const, revision: 4 };
  const recording = parseLandingSnapshot({ status: { state: 'touchdown' }, record: live });
  const saved = parseLandingSnapshot({ status: { state: 'idle' }, record });
  const empty = parseLandingSnapshot({ status: { state: 'idle' }, record: null });
  assert.ok(recording && saved && empty);
  assert.equal(parseLandingSnapshot({ status: { state: 'idle' } }), null);
  assert.equal(parseLandingSnapshot({ status: { state: 'idle' }, record: live }), null);
  assert.equal(parseLandingSnapshot({ status: { state: 'touchdown' }, record: null }), null);
  let state = initialPanelState(DEFAULT_PREFS);
  state = panelReducer(state, { type: 'landing_current', snapshot: saved });
  assert.equal(state.viewRecord, record);
  assert.equal(state.viewStage, 'final');
  assert.equal(state.history.length, 0);
  state = panelReducer(state, { type: 'landing_current', snapshot: empty });
  assert.equal(state.viewRecord, null);
  state = panelReducer(state, { type: 'landing_current', snapshot: recording });
  assert.equal(state.viewStage, 'provisional');
  assert.equal(state.status.state, 'touchdown');
  assert.equal(state.liveRevision, 4);
  state = panelReducer(state, { type: 'landing_live', record: { ...live, revision: 3 } });
  assert.equal(state.viewRecord, live);
  state = panelReducer(state, { type: 'cleared' });
  assert.equal(state.viewRecord, live);
  state = panelReducer(state, { type: 'tab', tab: 'history' });
  state = panelReducer(state, { type: 'history_expand_request', id: 'other' });
  state = panelReducer(state, { type: 'landing_current', snapshot: saved });
  state = panelReducer(state, { type: 'landing_current', snapshot: recording });
  assert.equal(state.viewStage, 'final');
  assert.equal(state.viewRecord, record);
  assert.equal(state.status.state, 'idle');
  assert.equal(state.tab, 'history');
  assert.equal(state.pendingHistoryDetailId, 'other');
  assert.equal(state.history.length, 0);
  const approach = parseLandingSnapshot({ status: { state: 'approach', aglFt: 500 }, record: null });
  assert.ok(approach);
  state = panelReducer(state, { type: 'landing_current', snapshot: approach });
  assert.equal(state.approachSample?.aglFt, 500);
  assert.equal(state.lastFinal, null);
  assert.equal(state.viewRecord, null);
});

test('resume keeps paginated history and expanded detail when the first page is unchanged', () => {
  const first = sampleSummary();
  const second = { ...sampleSummary(), id: 'second' };
  const stats = { count: 2, avgRateFpm: 184, avgPeakG: 1.21 };
  const page = { offset: 0, total: 2, stats, items: [first] };
  let state = panelReducer(initialPanelState(DEFAULT_PREFS), { type: 'history_page', page, append: false });
  state = panelReducer(state, { type: 'history_page', page: { ...page, offset: 1, items: [second] }, append: true });
  state = panelReducer(state, { type: 'history_expand_request', id: second.id });
  state = panelReducer(state, { type: 'landing_detail', record: { ...sampleRecord(), id: second.id } });
  state = panelReducer(state, { type: 'history_page', page, append: false });
  assert.equal(state.history.length, 2);
  assert.equal(state.historyExpandedRecord?.id, second.id);
  state = panelReducer(state, { type: 'history_page', page: { ...page, total: 1 }, append: false });
  assert.equal(state.history.length, 1);
  assert.equal(state.historyExpandedRecord, null);
});

test('status pill', () => {
  assert.equal(currentStatusKey(false, { state: 'idle' }), 'status.offline');
  assert.equal(currentStatusKey(true, { state: 'idle' }), 'status.monitoring');
  assert.equal(currentStatusKey(true, { state: 'approach' }), 'status.approaching');
  assert.equal(currentStatusKey(true, { state: 'touchdown' }), 'status.recording');
  assert.equal(currentStatusKey(true, { state: 'rollout' }), 'status.recording');
});


test('centerlineParts treats tiny values as on centreline', () => {
  assert.equal(centerlineParts(0.1, 'aviation', 'en').text, 'On centerline');
  assert.equal(centerlineParts(0.3, 'aviation', 'en').text, 'Right 0.3 ft');
  assert.equal(centerlineParts(-0.3, 'metric', 'zh-CN').text, '左侧 0.1 m');
});


test('LA-MSFS window uses native two-axis resizing in the XML, shipped SPB and HTML', () => {
  const pkg = join(dirname(fileURLToPath(import.meta.url)), '..', '..', 'package');
  const definition = readFileSync(join(pkg, 'panel/PackageSources/la-msfs-panel.xml'), 'utf8');
  const panel = readFileSync(join(pkg, 'static/html_ui/InGamePanels/LA-MSFS/Panel.html'), 'utf8');
  assert.match(definition, /resizeDirections="Both"/);
  assert.match(panel, /<ingame-ui\s[^>]*title="LA-MSFS"/);
  assert.match(panel, /resize="both"/);
  assert.match(panel, /content-fit="true"/);
  // The SDK serializes these consecutive numeric properties as index/value pairs.
  const fields = ['minWidth', 'minHeight', 'defaultWidth', 'defaultHeight', 'defaultTop', 'defaultLeft'];
  const expected = Buffer.alloc((fields.length + 1) * 8);
  expected.writeUInt32LE(9, 0);
  expected.writeUInt32LE(3, 4); // EResizeType.BOTH
  fields.forEach((key, i) => {
    const value = Number(new RegExp(`${key}="([0-9.]+)"`).exec(definition)?.[1]);
    assert.ok(Number.isFinite(value));
    expected.writeUInt32LE(i + 10, 8 * (i + 1));
    expected.writeFloatLE(value, 8 * (i + 1) + 4);
  });
  const spb = readFileSync(join(pkg, 'prebuilt/InGamePanels/la-msfs-panel.spb'));
  assert.ok(spb.includes(expected), 'the packaged panel must match the source definition');
});

test('Coherent GT compatibility: no post-ES2015 runtime APIs in UI source', () => {
  const root = join(dirname(fileURLToPath(import.meta.url)), '..', 'src');
  const files: string[] = [];
  const walk = (dir: string) => {
    for (const name of readdirSync(dir)) {
      const full = join(dir, name);
      if (statSync(full).isDirectory()) walk(full);
      else if (/\.(ts|tsx)$/.test(name)) files.push(full);
    }
  };
  walk(root);
  const forbidden = [
    /\.flatMap\(/,
    /\.flat\(/,
    /Object\.(entries|values|fromEntries)\(/,
    /\.(padStart|padEnd|trimStart|trimEnd|matchAll|replaceAll|at)\(/,
    /Promise\.(allSettled|finally|any)\(/,
    /\bstructuredClone\b/,
    /\bqueueMicrotask\b/,
  ];
  const hits: string[] = [];
  for (const file of files) {
    const text = readFileSync(file, 'utf8');
    for (const re of forbidden) {
      if (re.test(text)) hits.push(`${file}: ${re}`);
    }
  }
  assert.deepEqual(hits, []);
});

test('state: landing final stays on the landing tab and does not expand history', () => {
  let state = initialPanelState(DEFAULT_PREFS);
  const rec = sampleRecord();
  state = panelReducer(state, { type: 'landing_final', record: rec });
  assert.equal(state.tab, 'landing');
  assert.equal(state.viewRecord?.id, rec.id);
  assert.equal(state.viewStage, 'final');
  assert.equal(state.historyExpandedId, null);
  assert.equal(state.historyExpandedRecord, null);
  assert.equal(state.historyExpandedLoading, false);
  assert.equal(state.history[0].id, rec.id);

  // A user who is on another tab is not yanked away by a new landing.
  let onHistory = initialPanelState(DEFAULT_PREFS);
  onHistory = panelReducer(onHistory, { type: 'tab', tab: 'history' });
  onHistory = panelReducer(onHistory, { type: 'landing_final', record: rec });
  assert.equal(onHistory.tab, 'history');
  assert.equal(onHistory.historyExpandedId, null);
  assert.equal(onHistory.viewRecord?.id, rec.id);

  // Manual expansion still works.
  state = panelReducer(state, { type: 'history_expand_request', id: rec.id });
  assert.equal(state.historyExpandedId, rec.id);
  assert.equal(state.historyExpandedLoading, true);
  state = panelReducer(state, { type: 'landing_detail', record: rec });
  assert.equal(state.historyExpandedLoading, false);
  assert.equal(state.historyExpandedRecord?.id, rec.id);
  assert.equal(state.tab, 'landing');

  state = panelReducer(state, { type: 'history_expand_collapse' });
  assert.equal(state.historyExpandedId, null);
  assert.equal(state.historyExpandedRecord, null);

  // Opening the panel with existing history must leave the landing view
  // empty: previous-session records are only shown by expanding them in
  // History, not on the landing tab.
  let fresh = initialPanelState(DEFAULT_PREFS);
  fresh = panelReducer(fresh, {
    type: 'history_page',
    page: { offset: 0, total: 1, stats: { count: 1, avgRateFpm: 184, avgPeakG: 1.21 }, items: [sampleSummary()] },
    append: false,
  });
  assert.equal(fresh.tab, 'landing');
  assert.equal(fresh.viewRecord, null);
  assert.equal(fresh.viewStage, null);
  assert.equal(fresh.lastFinal, null);
  assert.equal(fresh.historyExpandedId, null);
  assert.equal(fresh.historyExpandedRecord, null);
  assert.equal(fresh.history.length, 1);
  assert.deepEqual(fresh.ratingThresholds, DEFAULT_RATING_THRESHOLDS);

  fresh = panelReducer(fresh, { type: 'config', thresholds: {
    rateSmoothFpm: 80,
    rateStableFpm: 200,
    rateFirmFpm: 400,
    gSmooth: 1.1,
    gStable: 1.3,
    gFirm: 1.6,
  } });
  assert.equal(fresh.ratingThresholds.rateSmoothFpm, 80);
  assert.equal(fresh.ratingThresholds.gFirm, 1.6);
});
