// Rating thresholds shared by the panel and the browser preview. Canonical
// units match the WASM module: ft/min (positive down) and G.

import type { Rating, RatingThresholds } from './protocol';
import { FPM_TO_MPS, type UnitSystem } from './units';

export const DEFAULT_RATING_THRESHOLDS: RatingThresholds = {
  rateSmoothFpm: 120,
  rateStableFpm: 300,
  rateFirmFpm: 600,
  gSmooth: 1.25,
  gStable: 1.5,
  gFirm: 2,
};

function isFiniteNumber(v: unknown): v is number {
  return typeof v === 'number' && Number.isFinite(v);
}

export function isValidRatingThresholds(t: RatingThresholds): boolean {
  return (
    isFiniteNumber(t.rateSmoothFpm) &&
    isFiniteNumber(t.rateStableFpm) &&
    isFiniteNumber(t.rateFirmFpm) &&
    isFiniteNumber(t.gSmooth) &&
    isFiniteNumber(t.gStable) &&
    isFiniteNumber(t.gFirm) &&
    t.rateSmoothFpm > 0 &&
    t.rateSmoothFpm < t.rateStableFpm &&
    t.rateStableFpm < t.rateFirmFpm &&
    t.gSmooth > 0 &&
    t.gSmooth < t.gStable &&
    t.gStable < t.gFirm
  );
}

export function sanitizeRatingThresholds(raw: unknown): RatingThresholds | null {
  if (typeof raw !== 'object' || raw === null) return null;
  const o = raw as Record<string, unknown>;
  const t: RatingThresholds = {
    rateSmoothFpm: Number(o.rateSmoothFpm),
    rateStableFpm: Number(o.rateStableFpm),
    rateFirmFpm: Number(o.rateFirmFpm),
    gSmooth: Number(o.gSmooth),
    gStable: Number(o.gStable),
    gFirm: Number(o.gFirm),
  };
  return isValidRatingThresholds(t) ? t : null;
}

export function parseRatingConfigPayload(payload: unknown): RatingThresholds | null {
  if (typeof payload !== 'object' || payload === null) return null;
  const rating = (payload as Record<string, unknown>).rating;
  return sanitizeRatingThresholds(rating);
}

export function formatThresholdRate(fpm: number, units: UnitSystem): string {
  if (units === 'metric') return (fpm * FPM_TO_MPS).toFixed(3);
  return Number.isInteger(fpm) ? String(fpm) : fpm.toFixed(1);
}

export function formatThresholdG(g: number): string {
  return g.toFixed(2);
}

export function parseThresholdRate(text: string, units: UnitSystem): number | null {
  const n = Number(text.trim().replace(',', '.'));
  if (!Number.isFinite(n) || n <= 0) return null;
  const fpm = units === 'metric' ? n / FPM_TO_MPS : n;
  if (!Number.isFinite(fpm) || fpm <= 0) return null;
  return Math.round(fpm * 1000) / 1000;
}

export function parseThresholdG(text: string): number | null {
  const n = Number(text.trim().replace(',', '.'));
  if (!Number.isFinite(n) || n <= 0) return null;
  return Math.round(n * 1000) / 1000;
}

function worseRating(a: Rating, b: Rating): Rating {
  const order: Record<Rating, number> = { smooth: 0, stable: 1, firm: 2, hard: 3 };
  return order[a] >= order[b] ? a : b;
}

export function rateRatingValue(rateFpm: number, t: RatingThresholds): Rating {
  if (rateFpm <= t.rateSmoothFpm) return 'smooth';
  if (rateFpm <= t.rateStableFpm) return 'stable';
  if (rateFpm <= t.rateFirmFpm) return 'firm';
  return 'hard';
}

export function gRatingValue(peakG: number, t: RatingThresholds): Rating {
  if (peakG <= t.gSmooth) return 'smooth';
  if (peakG <= t.gStable) return 'stable';
  if (peakG <= t.gFirm) return 'firm';
  return 'hard';
}

export function overallRatingValue(rateFpm: number, peakG: number, t: RatingThresholds): Rating {
  return worseRating(rateRatingValue(rateFpm, t), gRatingValue(peakG, t));
}
