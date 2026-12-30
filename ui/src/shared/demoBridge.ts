// Browser-preview bridge. Generates realistic sample landings and answers the
// same CommBus commands as the WASM module. Never used in the simulator.

import type { Bridge, EventHandler } from './bridge';
import { DEFAULT_MONITORING, isMonitoringConfig, PAGE_SIZE, UI_COMMANDS, WASM_EVENTS, type HistoryPage, type LandingRecord, type LandingSnapshot, type LandingSummary, type Rating, type RatingThresholds } from './protocol';
import { DEFAULT_RATING_THRESHOLDS, overallRatingValue, sanitizeRatingThresholds } from './rating';

interface Spec {
  id: string;
  touchdownUtc: string;
  savedAtUtc: string;
  aircraft: { title: string; atcModel: string };
  airport: { ident: string; name: string } | null;
  runway: {
    designator: string;
    headingTrueDeg: number;
    lengthFt: number;
    widthFt: number;
    fromThresholdFt: number;
    centerlineOffsetFt: number;
  } | null;
  rateFpm: number;
  peakG: number;
  iasKt: number;
  gsKt: number;
  pitchDeg: number;
  bankDeg: number;
  crabDeg: number;
  windFromTrueDeg: number;
  windSpeedKt: number;
  rating: Rating;
  bounces?: Array<{ tSec: number; rateFpm: number; peakG: number; centerlineOffsetFt: number | null }>;
}

function makeRecord(spec: Spec): LandingRecord {
  const bounces = (spec.bounces ?? []).map((b) => ({
    tSec: b.tSec,
    airBeforeSec: 0.5,
    rateFpm: b.rateFpm,
    rateSource: 'latch' as const,
    peakG: b.peakG,
    centerlineOffsetFt: b.centerlineOffsetFt,
  }));
  let worst = { rateFpm: spec.rateFpm, peakG: spec.peakG, contactIndex: 0 };
  bounces.forEach((b, i) => {
    if (b.rateFpm > worst.rateFpm) {
      worst = { rateFpm: b.rateFpm, peakG: b.peakG, contactIndex: i + 1 };
    }
  });

  let wind = {
    fromTrueDeg: spec.windFromTrueDeg,
    speedKt: spec.windSpeedKt,
    headwindKt: null as number | null,
    crosswindKt: null as number | null,
  };
  if (spec.runway) {
    const rel = ((spec.windFromTrueDeg - spec.runway.headingTrueDeg) * Math.PI) / 180;
    wind = {
      ...wind,
      headwindKt: spec.windSpeedKt * Math.cos(rel),
      crosswindKt: spec.windSpeedKt * Math.sin(rel),
    };
  }

  const percentAlong = spec.runway ? spec.runway.fromThresholdFt / spec.runway.lengthFt : 0;
  return {
    schema: 1,
    id: spec.id,
    appVersion: '0.1.1',
    savedAtUtc: spec.savedAtUtc,
    touchdownUtc: spec.touchdownUtc,
    aircraft: { title: spec.aircraft.title, atcModel: spec.aircraft.atcModel, category: 'Airplane' },
    airport: spec.airport,
    runway: spec.runway
      ? {
          designator: spec.runway.designator,
          headingTrueDeg: spec.runway.headingTrueDeg,
          lengthFt: spec.runway.lengthFt,
          widthFt: spec.runway.widthFt,
          thresholdLatDeg: 31.1432,
          thresholdLonDeg: 121.8051,
          touchdown: {
            fromThresholdFt: spec.runway.fromThresholdFt,
            centerlineOffsetFt: spec.runway.centerlineOffsetFt,
            percentAlong,
            beforeThreshold: spec.runway.fromThresholdFt < 0,
            overrun: spec.runway.fromThresholdFt > spec.runway.lengthFt,
          },
        }
      : null,
    touchdown: {
      lat: 31.1432,
      lon: 121.8051,
      rateFpm: spec.rateFpm,
      rateSource: 'latch',
      peakG: spec.peakG,
      accelBodyYPeak: 0.31,
      iasKt: spec.iasKt,
      gsKt: spec.gsKt,
      pitchDeg: spec.pitchDeg,
      bankDeg: spec.bankDeg,
      crabDeg: spec.crabDeg,
      headingTrueDeg: ((spec.runway?.headingTrueDeg ?? 356) + spec.crabDeg + 360) % 360,
      trackTrueDeg: spec.runway?.headingTrueDeg ?? 356,
      wind,
    },
    bounces,
    worst,
    bounceCount: bounces.length,
    rating: spec.rating,
    simRate: 1,
  };
}

function makeInitialRecords(): LandingRecord[] {
  return [
    makeRecord({
      id: '20260115T091000Z-0001',
      touchdownUtc: '2026-01-13T09:10:04Z',
      savedAtUtc: '2026-01-13T09:10:14Z',
      aircraft: { title: 'Cessna 172 Skyhawk', atcModel: 'C172' },
      airport: null,
      runway: null,
      rateFpm: 150,
      peakG: 1.1,
      iasKt: 62,
      gsKt: 64,
      pitchDeg: 6.1,
      bankDeg: -0.2,
      crabDeg: 1.2,
      windFromTrueDeg: 210,
      windSpeedKt: 6,
      rating: 'stable',
    }),
    makeRecord({
      id: '20260114T162000Z-0002',
      touchdownUtc: '2026-01-14T16:20:31Z',
      savedAtUtc: '2026-01-14T16:20:42Z',
      aircraft: { title: 'Boeing 777-300ER', atcModel: 'B77W' },
      airport: { ident: 'EGLL', name: 'London Heathrow' },
      runway: {
        designator: '27R',
        headingTrueDeg: 270,
        lengthFt: 12799,
        widthFt: 164,
        fromThresholdFt: 2900,
        centerlineOffsetFt: 12,
      },
      rateFpm: 620,
      peakG: 2.15,
      iasKt: 141,
      gsKt: 146,
      pitchDeg: 5.4,
      bankDeg: 1.1,
      crabDeg: -1.8,
      windFromTrueDeg: 290,
      windSpeedKt: 9,
      rating: 'hard',
    }),
    makeRecord({
      id: '20260114T214500Z-0003',
      touchdownUtc: '2026-01-14T21:45:12Z',
      savedAtUtc: '2026-01-14T21:45:22Z',
      aircraft: { title: 'Cessna 172 Skyhawk', atcModel: 'C172' },
      airport: { ident: 'ZGGG', name: 'Guangzhou Baiyun' },
      runway: {
        designator: '02L',
        headingTrueDeg: 20,
        lengthFt: 12467,
        widthFt: 197,
        fromThresholdFt: 1180,
        centerlineOffsetFt: 1.5,
      },
      rateFpm: 92,
      peakG: 1.08,
      iasKt: 58,
      gsKt: 61,
      pitchDeg: 7.4,
      bankDeg: 0.1,
      crabDeg: 0.2,
      windFromTrueDeg: 12,
      windSpeedKt: 5,
      rating: 'smooth',
    }),
    makeRecord({
      id: '20260115T120800Z-0004',
      touchdownUtc: '2026-01-15T12:08:44Z',
      savedAtUtc: '2026-01-15T12:08:55Z',
      aircraft: { title: 'Boeing 737-800', atcModel: 'B738' },
      airport: { ident: 'ZBAA', name: 'Beijing Capital' },
      runway: {
        designator: '01',
        headingTrueDeg: 4,
        lengthFt: 12468,
        widthFt: 164,
        fromThresholdFt: 1800,
        centerlineOffsetFt: -22,
      },
      rateFpm: 380,
      peakG: 1.72,
      iasKt: 139,
      gsKt: 143,
      pitchDeg: 4.1,
      bankDeg: -0.6,
      crabDeg: -1.2,
      windFromTrueDeg: 330,
      windSpeedKt: 11,
      rating: 'firm',
      bounces: [
        { tSec: 1.8, rateFpm: 412, peakG: 1.86, centerlineOffsetFt: -25 },
      ],
    }),
    makeRecord({
      id: '20260115T143208Z-0005',
      touchdownUtc: '2026-01-15T14:32:08Z',
      savedAtUtc: '2026-01-15T14:32:18Z',
      aircraft: { title: 'Airbus A320neo', atcModel: 'A20N' },
      airport: { ident: 'ZSPD', name: 'Shanghai Pudong Intl' },
      runway: {
        designator: '34L',
        headingTrueDeg: 342,
        lengthFt: 12467,
        widthFt: 197,
        fromThresholdFt: 1024,
        centerlineOffsetFt: 4.0,
      },
      rateFpm: 184,
      peakG: 1.21,
      iasKt: 148,
      gsKt: 151,
      pitchDeg: 4.2,
      bankDeg: 0.2,
      crabDeg: -0.4,
      windFromTrueDeg: 356,
      windSpeedKt: 12,
      rating: 'stable',
    }),
  ];
}

function toSummary(r: LandingRecord): LandingSummary {
  return {
    id: r.id,
    savedAtUtc: r.savedAtUtc,
    touchdownUtc: r.touchdownUtc,
    aircraftTitle: r.aircraft.title,
    aircraftModel: r.aircraft.atcModel,
    airportIdent: r.airport?.ident ?? '',
    airportName: r.airport?.name ?? '',
    runwayDesignator: r.runway?.designator ?? '',
    rateFpm: r.touchdown.rateFpm,
    peakG: r.touchdown.peakG,
    worstRateFpm: r.worst.rateFpm,
    worstPeakG: r.worst.peakG,
    bounceCount: r.bounceCount,
    rating: r.rating,
  };
}

function pageFor(records: LandingRecord[], offset: number, limit: number): HistoryPage {
  const total = records.length;
  const safeOffset = Math.max(0, offset);
  const safeLimit = Math.min(Math.max(1, limit || PAGE_SIZE), 20);
  const items: LandingSummary[] = [];
  for (let i = safeOffset; i < total && items.length < safeLimit; ++i) {
    items.push(toSummary(records[total - 1 - i]));
  }
  let sumRate = 0;
  let sumG = 0;
  for (const r of records) {
    sumRate += r.touchdown.rateFpm;
    sumG += r.touchdown.peakG;
  }
  return {
    offset: safeOffset,
    total,
    stats: {
      count: total,
      avgRateFpm: total > 0 ? sumRate / total : 0,
      avgPeakG: total > 0 ? sumG / total : 0,
    },
    items,
  };
}

export function createDemoBridge(): Bridge {
  const handlers = new Map<string, EventHandler[]>();
  let records = makeInitialRecords();
  const example = records[records.length - 1];
  let monitoring = { ...DEFAULT_MONITORING };
  let ratingThresholds: RatingThresholds = { ...DEFAULT_RATING_THRESHOLDS };
  let disposed = false;
  let liveCounter = 0;
  const empty: LandingSnapshot = { status: { state: 'idle' }, record: null };
  let current = empty;

  const emit = (event: string, payload: unknown): void => {
    if (disposed) return;
    for (const h of handlers.get(event) ?? []) h(payload);
  };
  const later = (fn: () => void, ms = 15): void => {
    window.setTimeout(() => {
      if (!disposed) fn();
    }, ms);
  };

  const simulateLanding = (): void => {
    if (!monitoring.monitoringEnabled) return;
    const token = ++liveCounter;
    const id = `demo-live-${token}`;
    const base = example;
    const live: LandingRecord = JSON.parse(JSON.stringify(base)) as LandingRecord;
    live.id = id;
    live.savedAtUtc = '2026-01-15T14:40:22Z';
    live.touchdownUtc = '2026-01-15T14:40:12Z';
    live.aircraft = { title: 'Airbus A320neo', atcModel: 'A20N', category: 'Airplane' };
    live.stage = 'provisional';
    live.revision = 1;
    live.touchdown.rateFpm = 126;
    live.touchdown.peakG = 1.12;
    live.rating = overallRatingValue(live.touchdown.rateFpm, live.touchdown.peakG, ratingThresholds);
    live.bounceCount = 0;
    live.bounces = [];
    live.worst = { rateFpm: 126, peakG: 1.12, contactIndex: 0 };

    live.touchdown.sideslipDeg = -0.3;
    const steps = 24;
    const approach = (step: number) => {
      if (liveCounter !== token) return;
      const progress = step / steps;
      const status = {
        state: 'approach' as const, aglFt: monitoring.approachAglFt * (1 - progress),
        vsFpm: 720 - 594 * progress * progress, iasKt: 152 - 4 * progress, gsKt: 146 + 5 * progress,
        gForce: 1.02 + 0.04 * Math.sin(step), bankDeg: -2.6 + 2.8 * progress, pitchDeg: 2.8 + 1.4 * progress,
        headingTrueDeg: 347 - 5.4 * progress, trackTrueDeg: 342, sideslipDeg: -0.6 + 0.4 * Math.sin(step / 3),
        windFromTrueDeg: (405 - 49 * progress) % 360, windSpeedKt: 14 - 2 * progress,
      };
      current = { status, record: null };
      emit(WASM_EVENTS.status, status);
      if (step < steps) later(() => approach(step + 1), 250);
    };
    approach(0);
    later(() => {
      if (liveCounter !== token) return;
      current = { status: { state: 'touchdown' }, record: live };
      emit(WASM_EVENTS.status, current.status);
      emit(WASM_EVENTS.landingLive, live);
    }, 6250);
    later(() => {
      if (liveCounter !== token) return;
      const final: LandingRecord = JSON.parse(JSON.stringify(live)) as LandingRecord;
      final.stage = 'final';
      final.revision = 2;
      final.savedAtUtc = '2026-01-15T14:40:22Z';
      final.bounceCount = 0;
      final.rating = overallRatingValue(final.touchdown.rateFpm, final.touchdown.peakG, ratingThresholds);
      records = [...records, final];
      current = { status: { state: 'idle' }, record: final };
      emit(WASM_EVENTS.status, current.status);
      emit(WASM_EVENTS.landingFinal, final);
      emit(WASM_EVENTS.historyPage, pageFor(records, 0, PAGE_SIZE));
    }, 8000);
  };

  if (typeof window !== 'undefined') {
    (window as unknown as { __laDemo?: unknown }).__laDemo = { simulateLanding };
  }

  return {
    on(event, handler) {
      const list = handlers.get(event);
      if (list) list.push(handler);
      else handlers.set(event, [handler]);
    },
    send(command, payload) {
      const args = (payload ?? {}) as Record<string, unknown>;
      if (command === UI_COMMANDS.ping) {
        later(() => emit(WASM_EVENTS.pong, { appVersion: '0.1.1', protocol: 1, demo: true }));
      } else if (command === UI_COMMANDS.landingCurrentGet) {
        later(() => emit(WASM_EVENTS.landingCurrent, current));
      } else if (command === UI_COMMANDS.historyGet) {
        const offset = typeof args.offset === 'number' ? args.offset : 0;
        const limit = typeof args.limit === 'number' ? args.limit : PAGE_SIZE;
        later(() => emit(WASM_EVENTS.historyPage, pageFor(records, offset, limit)));
      } else if (command === UI_COMMANDS.landingGet) {
        const id = String(args.id ?? '');
        const found = records.find((r) => r.id === id);
        later(() => {
          if (found) emit(WASM_EVENTS.landingDetail, found);
          else emit(WASM_EVENTS.error, { code: 'not_found', id });
        });
      } else if (command === UI_COMMANDS.historyDelete) {
        const index = records.findIndex((r) => r.id === args.id);
        if (index < 0) {
          later(() => emit(WASM_EVENTS.error, { code: 'not_found' }));
          return;
        }
        records.splice(index, 1);
        if (current.record?.id === args.id) current = empty;
        const stats = pageFor(records, 0, 1).stats;
        later(() => emit(WASM_EVENTS.historyDeleted, { id: args.id, stats }));
      } else if (command === UI_COMMANDS.historyClear) {
        records = [];
        if (current.record?.stage === 'final') current = empty;
        later(() => {
          emit(WASM_EVENTS.historyCleared, { ok: true });
          emit(WASM_EVENTS.historyPage, pageFor(records, 0, PAGE_SIZE));
        });
      } else if (command === UI_COMMANDS.exportCsv) {
        later(() => emit(WASM_EVENTS.exportDone, { ok: true, path: '\\work\\la-export-demo.csv' }), 120);
      } else if (command === UI_COMMANDS.configGet) {
        later(() => emit(WASM_EVENTS.config, { ...monitoring, rating: ratingThresholds }));
      } else if (command === UI_COMMANDS.configSet) {
        const next = args.rating === undefined ? ratingThresholds : sanitizeRatingThresholds(args.rating);
        const settings = { ...monitoring, ...args };
        if (!next || !isMonitoringConfig(settings)) {
          later(() => emit(WASM_EVENTS.error, { code: next ? 'invalid_config' : 'invalid_thresholds' }));
          return;
        }
        if (monitoring.monitoringEnabled && !settings.monitoringEnabled) {
          ++liveCounter;
          if (current.status.state !== 'idle') current = empty;
          emit(WASM_EVENTS.landingDiscard, { reason: 'disabled' });
        }
        monitoring = settings;
        ratingThresholds = next;
        later(() => emit(WASM_EVENTS.config, { ...monitoring, rating: ratingThresholds }));
      }
    },
    dispose() {
      disposed = true;
      handlers.clear();
    },
  };
}
