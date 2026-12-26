// Pure presentation logic shared by the panel and the Node tests. No DOM
// access here, so it can be tested directly in Node.

import { coordinateText, headingText, parseUtc, signedAngle, utcShort, utcTime } from './format';
import { t, type Locale, type MessageKey } from './i18n';
import type { Prefs } from './prefs';
import type { HistoryStats, LandingRecord, LandingSummary, Rating, StatusPayload, WindInfo } from './protocol';
import type { Side, UnitSystem } from './units';
import {
  altitudeValue,
  clamp,
  distanceText,
  distanceUnit,
  distanceValue,
  gText,
  gValue,
  percentValue,
  rateText,
  rateUnit,
  rateValue,
  sideOf,
  speedText,
  speedUnit,
  speedValue,
} from './units';

export type ResultStage = 'provisional' | 'final' | 'history';

export interface RatingView {
  key: Rating;
  label: string;
  tone: 'good' | 'accent' | 'warn' | 'bad';
}

export interface ResultMetric {
  key: string;
  label: string;
  value: string;
  sub?: string;
}

export interface BounceView {
  key: string;
  title: string;
  rate: string;
  g: string;
  centerline: string | null;
}

export interface RunwayGaugeView {
  label: string;
  position: number; // -1..1
  clamped: boolean;
  side: Side;
  text: string;
  value: string;
}

export interface RunwayView {
  designator: string;
  lengthFt: number;
  widthFt: number;
  percentAlong: number;
  centerlineOffsetFt: number;
  caption: string;
  gauge: RunwayGaugeView;
}

interface FlightReadings {
  rateValue: string;
  rateUnit: string;
  gValue: string;
  metrics: ResultMetric[];
}

export interface ApproachView extends FlightReadings {
  stage: 'approach';
  agl: string;
  altitudeUnit: string;
  heading: string;
  track: string;
  windAngle: number | null;
  crab: number | null;
}

export interface ResultView extends FlightReadings {
  id: string;
  stage: ResultStage;
  airportIdent: string;
  airportName: string;
  runwayLabel: string | null;
  aircraft: string;
  time: string;
  rating: RatingView;
  bounceHeadline: string | null;
  bounces: BounceView[];
  runway: RunwayView | null;
  coordinates: string | null;
  statusLine: string;
}

export interface HistoryRowView {
  id: string;
  when: string;
  place: string;
  aircraft: string;
  rate: string;
  g: string;
  bounces: string;
  rating: RatingView;
}

export function ratingTone(rating: Rating): RatingView['tone'] {
  switch (rating) {
    case 'smooth':
      return 'good';
    case 'stable':
      return 'accent';
    case 'firm':
      return 'warn';
    case 'hard':
      return 'bad';
  }
}

export function ratingView(rating: Rating, locale: Locale): RatingView {
  return {
    key: rating,
    label: t(locale, `rating.${rating}` as MessageKey),
    tone: ratingTone(rating),
  };
}

export interface CenterlineParts {
  side: Side;
  value: string;
  text: string;
  shortText: string;
}

export function centerlineParts(offsetFt: number, units: UnitSystem, locale: Locale): CenterlineParts {
  const side = sideOf(offsetFt, 0.16);
  const value = `${distanceValue(offsetFt, units, 'offset')} ${distanceUnit(units)}`;
  let text: string;
  let shortText: string;
  if (side === 'center') {
    text = t(locale, 'landing.centerlineCenter');
    shortText = t(locale, 'landing.centerlineShortCenter');
  } else if (side === 'right') {
    text = t(locale, 'landing.centerlineRight', { value });
    shortText = t(locale, 'landing.centerlineShortRight', { value });
  } else {
    text = t(locale, 'landing.centerlineLeft', { value });
    shortText = t(locale, 'landing.centerlineShortLeft', { value });
  }
  return { side, value, text, shortText };
}

function sideAngleText(deg: number, locale: Locale): string {
  const side = sideOf(deg, 0.05);
  const angle = `${Math.abs(deg).toFixed(1)}°`;
  if (side === 'center') return t(locale, 'landing.sideCenter', { angle });
  return t(locale, side === 'right' ? 'landing.sideRight' : 'landing.sideLeft', { angle });
}

function windMetric(w: WindInfo, units: UnitSystem, locale: Locale): ResultMetric {
  if (!(w.speedKt >= 0.5)) {
    return { key: 'wind', label: t(locale, 'landing.wind'), value: t(locale, 'landing.windCalm') };
  }
  const value = `${headingText(w.fromTrueDeg)} · ${speedText(w.speedKt, units)}`;
  const parts: string[] = [];
  if (typeof w.headwindKt === 'number' && Number.isFinite(w.headwindKt) && Math.abs(w.headwindKt) >= 0.05) {
    const key: MessageKey = w.headwindKt >= 0 ? 'landing.windHeadwind' : 'landing.windTailwind';
    parts.push(t(locale, key, { value: speedText(Math.abs(w.headwindKt), units) }));
  }
  if (typeof w.crosswindKt === 'number' && Number.isFinite(w.crosswindKt) && Math.abs(w.crosswindKt) >= 0.05) {
    const key: MessageKey = w.crosswindKt >= 0 ? 'landing.windCrossRight' : 'landing.windCrossLeft';
    parts.push(t(locale, key, { value: speedText(Math.abs(w.crosswindKt), units) }));
  }
  const metric: ResultMetric = { key: 'wind', label: t(locale, 'landing.wind'), value };
  if (parts.length > 0) metric.sub = parts.join('\n');
  return metric;
}

type FlightSample = Pick<StatusPayload, 'iasKt' | 'gsKt' | 'sideslipDeg' | 'bankDeg' | 'pitchDeg'>;

function flightMetrics(sample: FlightSample, wind: WindInfo | null, crab: number | null,
                       units: UnitSystem, locale: Locale): ResultMetric[] {
  const speed = (kt?: number) => kt === undefined ? '—' : speedValue(kt, units);
  const beta = sample.sideslipDeg;
  return [
    { key: 'speeds', label: t(locale, 'landing.iasGs'),
      value: `${speed(sample.iasKt)} / ${speed(sample.gsKt)} ${speedUnit(units)}` },
    wind ? windMetric(wind, units, locale) : { key: 'wind', label: t(locale, 'landing.wind'), value: '—' },
    { key: 'sideslip', label: t(locale, 'landing.sideslip'),
      value: typeof beta === 'number' && Number.isFinite(beta) ? `${signedAngle(beta)}°` : '—' },
    { key: 'crab', label: t(locale, 'landing.crab'), value: crab === null ? '—' : sideAngleText(crab, locale) },
    { key: 'bank', label: t(locale, 'landing.bank'),
      value: sample.bankDeg === undefined ? '—' : sideAngleText(sample.bankDeg, locale) },
    { key: 'pitch', label: t(locale, 'landing.pitch'),
      value: sample.pitchDeg === undefined ? '—' : `${signedAngle(sample.pitchDeg)}°` },
  ];
}

function runwayView(record: LandingRecord, units: UnitSystem, locale: Locale): RunwayView | null {
  const rwy = record.runway;
  if (!rwy) return null;
  const td = rwy.touchdown;
  let caption: string;
  if (td.beforeThreshold && td.fromThresholdFt < 0) {
    caption = t(locale, 'landing.beforeThreshold', {
      distance: distanceText(-td.fromThresholdFt, units, 'threshold'),
    });
  } else if (td.overrun && td.fromThresholdFt > rwy.lengthFt) {
    caption = t(locale, 'landing.overrun', {
      distance: distanceText(td.fromThresholdFt - rwy.lengthFt, units, 'threshold'),
    });
  } else {
    caption = t(locale, 'landing.runwayCaption', {
      distance: distanceText(td.fromThresholdFt, units, 'threshold'),
      percent: percentValue(td.percentAlong),
    });
  }

  const rangeM = 10;
  const rangeFt = units === 'metric' ? rangeM / 0.3048 : 30;
  const rangeLabel = units === 'metric' ? `${rangeM} m` : '30 ft';
  const cl = centerlineParts(td.centerlineOffsetFt, units, locale);
  const gauge: RunwayGaugeView = {
    label: t(locale, 'landing.gaugeHint', { range: rangeLabel }),
    position: clamp(td.centerlineOffsetFt / rangeFt, -1, 1),
    clamped: Math.abs(td.centerlineOffsetFt) > rangeFt,
    side: cl.side,
    text: cl.text,
    value: cl.value,
  };
  return {
    designator: rwy.designator,
    lengthFt: rwy.lengthFt,
    widthFt: rwy.widthFt,
    percentAlong: td.percentAlong,
    centerlineOffsetFt: td.centerlineOffsetFt,
    caption,
    gauge,
  };
}

export function formatResult(
  record: LandingRecord,
  prefs: Prefs,
  locale: Locale,
  stage: ResultStage = 'final',
): ResultView {
  const units = prefs.units;
  const td = record.touchdown;
  const airportIdent = record.airport?.ident ?? '';
  const airportName = record.airport?.name ?? '';
  const runwayLabel = record.runway
    ? t(locale, 'landing.runwayPrefix', { designator: record.runway.designator })
    : null;
  const aircraft =
    record.aircraft.title || record.aircraft.atcModel || t(locale, 'landing.unknownAircraft');

  const cl = record.runway
    ? centerlineParts(record.runway.touchdown.centerlineOffsetFt, units, locale)
    : null;
  const runway = runwayView(record, units, locale);
  const metrics = flightMetrics(td, td.wind, td.crabDeg, units, locale);
  metrics.push({
    key: 'centerline',
    label: t(locale, 'landing.centerline'),
    value: cl ? cl.text : '—',
  });
  metrics.push({
    key: 'bounces',
    label: t(locale, 'landing.bouncesLabel'),
    value: t(locale, 'landing.bouncesValue', { count: record.bounceCount }),
  });

  const bounces: BounceView[] = record.bounces.map((b, i) => {
    let centerline: string | null = null;
    if (typeof b.centerlineOffsetFt === 'number' && Number.isFinite(b.centerlineOffsetFt)) {
      centerline = centerlineParts(b.centerlineOffsetFt, units, locale).shortText;
    }
    return {
      key: `${record.id}-bounce-${i}`,
      title: t(locale, 'landing.contactTime', {
        index: i + 2,
        seconds: Math.max(0, b.tSec).toFixed(1),
      }),
      rate: rateText(b.rateFpm, units),
      g: gText(b.peakG),
      centerline,
    };
  });

  let bounceHeadline: string | null = null;
  if (record.bounceCount > 0) {
    bounceHeadline = t(locale, 'landing.bounceLine', {
      count: record.bounceCount,
      rate: rateText(record.worst.rateFpm, units),
      g: gValue(record.worst.peakG),
    });
  }

  let statusLine: string;
  if (stage === 'provisional') {
    statusLine = t(locale, 'landing.recording');
  } else if (stage === 'history') {
    statusLine = t(locale, 'landing.historyRecord', { time: utcTime(record.savedAtUtc) });
  } else {
    statusLine = t(locale, 'landing.savedAt', { time: utcTime(record.savedAtUtc) });
  }

  return {
    id: record.id,
    stage,
    airportIdent,
    airportName,
    runwayLabel,
    aircraft,
    time: utcTime(record.touchdownUtc),
    rateValue: rateValue(td.rateFpm, units),
    rateUnit: rateUnit(units),
    gValue: gValue(td.peakG),
    rating: ratingView(record.rating, locale),
    metrics,
    bounceHeadline,
    bounces,
    runway,
    coordinates: record.runway ? null : coordinateText(td.lat, td.lon),
    statusLine,
  };
}

export function formatApproach(status: StatusPayload, prefs: Prefs, locale: Locale): ApproachView | null {
  if (status.state !== 'approach') return null;
  const { units } = prefs;
  const { aglFt, vsFpm, headingTrueDeg, trackTrueDeg, windFromTrueDeg, windSpeedKt } = status;
  const crab = headingTrueDeg !== undefined && trackTrueDeg !== undefined
    ? ((headingTrueDeg - trackTrueDeg + 540) % 360) - 180 : null;
  // Before runway matching, use ground track for both the dial and components.
  let wind: WindInfo | null = null;
  let windAngle: number | null = null;
  if (windFromTrueDeg !== undefined && windSpeedKt !== undefined) {
    wind = { fromTrueDeg: windFromTrueDeg, speedKt: windSpeedKt, headwindKt: null, crosswindKt: null };
    if (trackTrueDeg !== undefined && windSpeedKt >= 0.5) {
      windAngle = windFromTrueDeg - trackTrueDeg;
      const angle = windAngle * Math.PI / 180;
      wind.headwindKt = Math.cos(angle) * windSpeedKt;
      wind.crosswindKt = Math.sin(angle) * windSpeedKt;
    }
  }
  return {
    stage: 'approach',
    rateValue: vsFpm === undefined ? '—' : rateValue(vsFpm, units, true),
    rateUnit: rateUnit(units),
    gValue: status.gForce === undefined ? '—' : gValue(status.gForce),
    agl: aglFt === undefined ? '—' : altitudeValue(Math.max(0, aglFt), units),
    altitudeUnit: distanceUnit(units),
    heading: headingTrueDeg === undefined ? '—' : headingText(headingTrueDeg),
    track: trackTrueDeg === undefined ? '—' : headingText(trackTrueDeg),
    metrics: flightMetrics(status, wind, crab, units, locale), windAngle, crab,
  };
}

function summaryPlace(s: LandingSummary, locale: Locale): string {
  const parts: string[] = [];
  if (s.airportIdent) parts.push(s.airportIdent);
  if (s.runwayDesignator) {
    parts.push(t(locale, 'landing.runwayPrefix', { designator: s.runwayDesignator }));
  }
  return parts.length > 0 ? parts.join(' · ') : t(locale, 'history.offField');
}

export function formatHistoryRows(
  items: LandingSummary[],
  prefs: Prefs,
  locale: Locale,
): HistoryRowView[] {
  const units = prefs.units;
  return items.map((s) => ({
    id: s.id,
    when: utcShort(s.touchdownUtc || s.savedAtUtc),
    place: summaryPlace(s, locale),
    aircraft: s.aircraftTitle || s.aircraftModel || t(locale, 'landing.unknownAircraft'),
    rate: rateText(s.rateFpm, units),
    g: gText(s.peakG),
    bounces:
      s.bounceCount === 1
        ? t(locale, 'history.bounceOne')
        : t(locale, 'history.bounceMany', { count: s.bounceCount }),
    rating: ratingView(s.rating, locale),
  }));
}

export function formatHistoryStats(
  stats: HistoryStats,
  prefs: Prefs,
  locale: Locale,
): string | null {
  if (stats.count <= 0) return null;
  return t(locale, 'history.summary', {
    count: stats.count,
    rate: rateText(stats.avgRateFpm, prefs.units),
    g: stats.avgPeakG.toFixed(2),
  });
}

export function currentStatusKey(connected: boolean, status: StatusPayload): MessageKey {
  if (!connected) return 'status.offline';
  if (status.state === 'approach') return 'status.approaching';
  if (status.state === 'touchdown' || status.state === 'rollout') return 'status.recording';
  return 'status.monitoring';
}

export function isValidUtc(iso: string): boolean {
  return parseUtc(iso) !== null;
}
