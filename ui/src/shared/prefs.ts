// UI preferences. Stored in the simulator's dataStorage when available,
// falling back to localStorage in the browser preview. Never used for landing
// history.

import type { LanguagePref } from './i18n';
import type { UnitSystem } from './units';

export interface Prefs {
  units: UnitSystem;
  language: LanguagePref;
}

export const PREFS_KEY = 'la.prefs.v1';

export const DEFAULT_PREFS: Prefs = {
  units: 'aviation',
  language: 'auto',
};

// MSFS provides dataStorage.js in every panel view. GetStoredData may return
// null/undefined before the dataStorageReady event fires, so a missing value
// must fall through instead of stopping the lookup.
declare function GetStoredData(key: string): string | null | undefined;
declare function SetStoredData(key: string, value: string): unknown;

function localStorageGet(key: string): string | null {
  try {
    if (typeof window !== 'undefined' && window.localStorage) {
      return window.localStorage.getItem(key);
    }
  } catch (err) {
    // localStorage can be unavailable in some Coherent contexts.
  }
  return null;
}

function localStorageSet(key: string, value: string): void {
  try {
    if (typeof window !== 'undefined' && window.localStorage) {
      window.localStorage.setItem(key, value);
    }
  } catch (err) {
    // ignore: preferences are best-effort
  }
}

function storageGet(key: string): string | null {
  try {
    if (typeof GetStoredData === 'function') {
      const v = GetStoredData(key);
      if (typeof v === 'string' && v.length > 0) return v;
    }
  } catch (err) {
    // fall through to localStorage
  }
  return localStorageGet(key);
}

function storageSet(key: string, value: string): void {
  try {
    if (typeof SetStoredData === 'function') SetStoredData(key, value);
  } catch (err) {
    // fall through to localStorage
  }
  // Also write localStorage as a synchronous backup; dataStorage is
  // authoritative and persistent across simulator sessions.
  localStorageSet(key, value);
}

export function sanitizePrefs(raw: unknown): Prefs {
  const p = { ...DEFAULT_PREFS };
  if (typeof raw !== 'object' || raw === null) return p;
  const o = raw as Record<string, unknown>;
  if (o.units === 'aviation' || o.units === 'metric') p.units = o.units;
  if (o.language === 'auto' || o.language === 'zh-CN' || o.language === 'en') {
    p.language = o.language;
  }
  return p;
}

export function loadPrefs(): Prefs {
  const raw = storageGet(PREFS_KEY);
  if (!raw) return { ...DEFAULT_PREFS };
  try {
    return sanitizePrefs(JSON.parse(raw));
  } catch {
    return { ...DEFAULT_PREFS };
  }
}

export function savePrefs(prefs: Prefs): void {
  storageSet(PREFS_KEY, JSON.stringify(prefs));
}
