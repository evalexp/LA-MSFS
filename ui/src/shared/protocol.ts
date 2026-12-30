// Shared data contract between the WASM module and the UI. Field names and
// units mirror docs/design-draft.md section 8. All units are canonical:
// feet, feet per minute (positive DOWN), knots, degrees true, feet AGL.

export type Rating = 'smooth' | 'stable' | 'firm' | 'hard';

export type RateSource = 'latch' | 'vs_fallback';

export interface AircraftInfo {
  title: string;
  atcModel: string;
  category: string;
}

export interface AirportInfo {
  ident: string;
  name: string;
}

export interface WindInfo {
  fromTrueDeg: number;
  speedKt: number;
  headwindKt: number | null;
  crosswindKt: number | null;
}

export interface TouchdownInfo {
  lat: number;
  lon: number;
  rateFpm: number;
  rateSource: RateSource;
  peakG: number;
  accelBodyYPeak: number;
  iasKt: number;
  gsKt: number;
  pitchDeg: number;
  bankDeg: number;
  crabDeg: number;
  sideslipDeg?: number; // INCIDENCE BETA is absent in older history.
  headingTrueDeg: number;
  trackTrueDeg: number;
  wind: WindInfo;
}

export interface BounceInfo {
  tSec: number;
  airBeforeSec: number;
  rateFpm: number;
  rateSource: RateSource;
  peakG: number;
  centerlineOffsetFt: number | null;
}

export interface RunwayTouchdownInfo {
  fromThresholdFt: number;
  centerlineOffsetFt: number;
  percentAlong: number;
  beforeThreshold: boolean;
  overrun: boolean;
}

export interface RunwayInfo {
  designator: string;
  headingTrueDeg: number;
  lengthFt: number;
  widthFt: number;
  thresholdLatDeg: number;
  thresholdLonDeg: number;
  touchdown: RunwayTouchdownInfo;
}

export interface LandingRecord {
  schema: number;
  stage?: 'provisional' | 'final';
  revision?: number;
  id: string;
  appVersion: string;
  savedAtUtc: string;
  touchdownUtc: string;
  aircraft: AircraftInfo;
  airport: AirportInfo | null;
  runway: RunwayInfo | null;
  touchdown: TouchdownInfo;
  bounces: BounceInfo[];
  worst: { rateFpm: number; peakG: number; contactIndex: number };
  bounceCount: number;
  rating: Rating;
  simRate: number;
}

export interface LandingSummary {
  id: string;
  savedAtUtc: string;
  touchdownUtc: string;
  aircraftTitle: string;
  aircraftModel: string;
  airportIdent: string;
  airportName: string;
  runwayDesignator: string;
  rateFpm: number;
  peakG: number;
  worstRateFpm: number;
  worstPeakG: number;
  bounceCount: number;
  rating: Rating;
}

export interface HistoryStats {
  count: number;
  avgRateFpm: number;
  avgPeakG: number;
}

export interface HistoryPage {
  offset: number;
  total: number;
  stats: HistoryStats;
  items: LandingSummary[];
}

export type ApproachState = 'idle' | 'approach' | 'touchdown' | 'rollout';

export interface RatingThresholds {
  rateSmoothFpm: number;
  rateStableFpm: number;
  rateFirmFpm: number;
  gSmooth: number;
  gStable: number;
  gFirm: number;
}

export interface MonitoringConfig {
  monitoringEnabled: boolean;
  diagnosticsEnabled: boolean;
  approachAglFt: number;
}

export const DEFAULT_MONITORING: MonitoringConfig = {
  monitoringEnabled: true, diagnosticsEnabled: false, approachAglFt: 1500,
};

export function isMonitoringConfig(raw: unknown): raw is MonitoringConfig {
  return isObject(raw) && typeof raw.monitoringEnabled === 'boolean' && typeof raw.diagnosticsEnabled === 'boolean' &&
    typeof raw.approachAglFt === 'number' && raw.approachAglFt >= 50 && raw.approachAglFt <= 10000;
}

export interface StatusPayload {
  state: ApproachState;
  aglFt?: number;
  vsFpm?: number; // positive down
  iasKt?: number;
  gsKt?: number;
  gForce?: number;
  windFromTrueDeg?: number;
  windSpeedKt?: number;
  headingTrueDeg?: number;
  trackTrueDeg?: number;
  sideslipDeg?: number;
  bankDeg?: number;
  pitchDeg?: number;
}

const approachFields = [
  'aglFt', 'vsFpm', 'iasKt', 'gsKt', 'gForce', 'windFromTrueDeg', 'windSpeedKt',
  'headingTrueDeg', 'trackTrueDeg', 'sideslipDeg', 'bankDeg', 'pitchDeg',
] as const;

export function parseStatus(payload: unknown): StatusPayload | null {
  if (!isObject(payload)) return null;
  const state = payload.state;
  if (state !== 'idle' && state !== 'approach' && state !== 'touchdown' && state !== 'rollout') return null;
  const status: StatusPayload = { state };
  if (state === 'approach') {
    for (const key of approachFields) {
      const value = payload[key];
      if (typeof value === 'number' && Number.isFinite(value)) status[key] = value;
    }
  }
  return status;
}

export interface DiscardPayload {
  reason?: string;
  id?: string;
}

export interface ExportDonePayload {
  ok?: boolean;
  path?: string;
  error?: string;
}

export interface ErrorPayload {
  code?: string;
  message?: string;
  id?: string;
}

export interface LandingSnapshot {
  status: StatusPayload;
  record: LandingRecord | null;
}

// An explicit empty snapshot clears a previous flight. Malformed or partial
// messages must not clear a good landing or render a mismatched phase.
export function parseLandingSnapshot(payload: unknown): LandingSnapshot | null {
  if (!isObject(payload)) return null;
  const status = parseStatus(payload.status);
  const record = payload.record;
  if (!status) return null;
  if (record === null) {
    return status.state === 'idle' || status.state === 'approach' ? { status, record } : null;
  }
  if (!isLandingRecord(record)) return null;
  if (record.stage === 'provisional') {
    return status.state === 'touchdown' ? { status, record } : null;
  }
  return status.state === 'idle' && (!record.stage || record.stage === 'final') ? { status, record } : null;
}

export const WASM_EVENTS = {
  status: 'la.status',
  landingCurrent: 'la.landing.current',
  landingLive: 'la.landing.live',
  landingFinal: 'la.landing.final',
  landingDiscard: 'la.landing.discard',
  historyPage: 'la.history.page',
  landingDetail: 'la.landing.detail',
  historyCleared: 'la.history.cleared',
  historyDeleted: 'la.history.deleted',
  exportDone: 'la.export.done',
  error: 'la.error',
  config: 'la.config',
  pong: 'la.pong',
} as const;

export const UI_COMMANDS = {
  historyGet: 'la.history.get',
  landingGet: 'la.landing.get',
  landingCurrentGet: 'la.landing.current.get',
  historyClear: 'la.history.clear',
  historyDelete: 'la.history.delete',
  exportCsv: 'la.export.csv',
  ping: 'la.ping',
  diag: 'la.diag',
  configGet: 'la.config.get',
  configSet: 'la.config.set',
} as const;

export const PAGE_SIZE = 10;

export function isObject(v: unknown): v is Record<string, unknown> {
  return typeof v === 'object' && v !== null && !Array.isArray(v);
}

export function parsePayload<T = unknown>(raw: unknown): T | null {
  if (typeof raw === 'string') {
    // CommBus passes the WASM buffer including its trailing NUL terminator.
    const text = raw.replace(/\0+$/, '');
    try {
      return JSON.parse(text) as T;
    } catch {
      return null;
    }
  }
  if (isObject(raw)) return raw as T;
  return null;
}

export function isLandingRecord(v: unknown): v is LandingRecord {
  if (!isObject(v)) return false;
  if (typeof v.id !== 'string' || v.id.length === 0) return false;
  if (!isObject(v.touchdown)) return false;
  if (!isObject(v.aircraft)) return false;
  return typeof v.touchdown.rateFpm === 'number' && typeof v.touchdown.peakG === 'number';
}

export function isHistoryPage(v: unknown): v is HistoryPage {
  if (!isObject(v)) return false;
  return typeof v.offset === 'number' && typeof v.total === 'number' && Array.isArray(v.items);
}

export function isRating(v: unknown): v is Rating {
  return v === 'smooth' || v === 'stable' || v === 'firm' || v === 'hard';
}
