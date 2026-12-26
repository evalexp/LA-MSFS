// Unit conversions. Canonical storage stays in aviation units; only display
// values are converted here. Pure functions so they can be unit tested in Node.

export type UnitSystem = 'aviation' | 'metric';

export const FEET_TO_METERS = 0.3048;
export const KT_TO_KMH = 1.852;
export const FPM_TO_MPS = 0.00508;

export interface Quantity {
  value: string;
  unit: string;
}

function cleanZero(text: string): string {
  return /^-0(\.0+)?$/.test(text) ? text.slice(1) : text;
}

function groupThousands(intText: string): string {
  const neg = intText.startsWith('-');
  const digits = neg ? intText.slice(1) : intText;
  const grouped = digits.replace(/\B(?=(\d{3})+(?!\d))/g, ',');
  return neg ? `-${grouped}` : grouped;
}

export function rateUnit(units: UnitSystem): string {
  return units === 'metric' ? 'm/s' : 'ft/min';
}

// The core uses positive down. Only live vertical speed can represent a climb.
export function rateValue(rateFpm: number, units: UnitSystem, live = false): string {
  const value = units === 'metric' ? rateFpm * FPM_TO_MPS : rateFpm;
  const decimals = units === 'metric' ? 1 : 0;
  const abs = Math.abs(value);
  const text = abs.toFixed(decimals);
  if (Number(text) === 0) return decimals === 0 ? '0' : '0.0';
  return live && rateFpm < 0 ? `+${text}` : `-${text}`;
}

export function rateText(rateFpm: number, units: UnitSystem): string {
  return `${rateValue(rateFpm, units)} ${rateUnit(units)}`;
}

export function gValue(peakG: number): string {
  return peakG.toFixed(2);
}

export function gText(peakG: number): string {
  return `${gValue(peakG)} G`;
}

export function speedUnit(units: UnitSystem): string {
  return units === 'metric' ? 'km/h' : 'kt';
}

export function speedValue(kt: number, units: UnitSystem): string {
  const value = units === 'metric' ? kt * KT_TO_KMH : kt;
  return String(Math.round(Math.abs(value)));
}

export function speedText(kt: number, units: UnitSystem): string {
  return `${speedValue(kt, units)} ${speedUnit(units)}`;
}

export function altitudeValue(ft: number, units: UnitSystem): string {
  const value = units === 'metric' ? ft * FEET_TO_METERS : ft;
  return groupThousands(String(Math.round(Math.abs(value))));
}

export function altitudeText(ft: number, units: UnitSystem): string {
  return `${altitudeValue(ft, units)} ${units === 'metric' ? 'm' : 'ft'}`;
}

// Editable AGL values use ungrouped numbers so a thousands separator is
// never mistaken for a decimal separator. Store the original feet on no-op.
export function approachHeightInput(ft: number, units: UnitSystem): string {
  return String(Number((units === 'metric' ? ft * FEET_TO_METERS : ft).toFixed(2)));
}

export function parseApproachHeight(text: string, units: UnitSystem): number | null {
  const raw = text.trim();
  if (!/^\d+(\.\d+)?$/.test(raw)) return null;
  const ft = units === 'metric' ? Number(raw) / FEET_TO_METERS : Number(raw);
  return ft >= 50 && ft <= 10000 ? ft : null;
}

export type DistanceKind = 'offset' | 'threshold' | 'small';

export function distanceValue(ft: number, units: UnitSystem, kind: DistanceKind): string {
  const value = units === 'metric' ? ft * FEET_TO_METERS : ft;
  if (kind === 'offset') {
    const abs = Math.abs(value);
    const text = abs.toFixed(1);
    return Number(text) === 0 ? '0.0' : text;
  }
  if (kind === 'small') {
    const abs = Math.abs(value);
    const text = abs.toFixed(1);
    return Number(text) === 0 ? '0.0' : cleanZero(text);
  }
  return groupThousands(String(Math.round(Math.abs(value))));
}

export function distanceUnit(units: UnitSystem): string {
  return units === 'metric' ? 'm' : 'ft';
}

export function distanceText(ft: number, units: UnitSystem, kind: DistanceKind): string {
  return `${distanceValue(ft, units, kind)} ${distanceUnit(units)}`;
}

export function signedDistanceValue(ft: number, units: UnitSystem, kind: DistanceKind): string {
  const value = units === 'metric' ? ft * FEET_TO_METERS : ft;
  if (kind === 'offset') return `${value < 0 ? '-' : ''}${distanceValue(ft, units, kind)}`;
  return cleanZero(value.toFixed(1));
}

export function signedDistanceText(ft: number, units: UnitSystem, kind: DistanceKind): string {
  return `${signedDistanceValue(ft, units, kind)} ${distanceUnit(units)}`;
}

export function percentValue(ratio: number): string {
  return `${(ratio * 100).toFixed(1)}%`;
}

export function clamp(v: number, min: number, max: number): number {
  return v < min ? min : v > max ? max : v;
}

// Smallest signed side for values such as centreline offset, crab and bank.
export type Side = 'left' | 'right' | 'center';

export function sideOf(value: number, epsilon = 0.05): Side {
  if (Math.abs(value) < epsilon) return 'center';
  return value < 0 ? 'left' : 'right';
}
