// Small, dependency-free formatting helpers that behave identically in the
// browser preview and in Coherent GT.

export interface UtcParts {
  date: string;
  time: string;
  hourMinute: string;
}

const ISO_UTC = /^(\d{4})-(\d{2})-(\d{2})T(\d{2}):(\d{2})/;

function padZero(value: number, width: number): string {
  let text = String(value);
  while (text.length < width) text = '0' + text;
  return text;
}

export function parseUtc(iso: string | null | undefined): UtcParts | null {
  if (!iso) return null;
  const m = ISO_UTC.exec(iso);
  if (!m) return null;
  const date = `${m[1]}-${m[2]}-${m[3]}`;
  const hm = `${m[2]}-${m[3]} ${m[4]}:${m[5]}Z`;
  return { date, time: `${m[4]}:${m[5]}Z`, hourMinute: hm };
}

export function utcTime(iso: string | null | undefined): string {
  const p = parseUtc(iso);
  return p ? p.time : '—';
}

export function utcDate(iso: string | null | undefined): string {
  const p = parseUtc(iso);
  return p ? p.date : '—';
}

export function utcShort(iso: string | null | undefined): string {
  const p = parseUtc(iso);
  return p ? p.hourMinute : '—';
}

export function headingText(deg: number): string {
  if (!Number.isFinite(deg)) return '—';
  const wrapped = ((Math.round(deg) % 360) + 360) % 360;
  return `${padZero(wrapped, 3)}°`;
}

export function signedAngle(deg: number, decimals = 1): string {
  if (!Number.isFinite(deg)) return '—';
  const abs = Math.abs(deg).toFixed(decimals);
  if (Number(abs) === 0) return (0).toFixed(decimals);
  return `${deg < 0 ? '-' : '+'}${abs}`;
}

// Flight simulators commonly write positions in DMS. Used only for the
// "runway not matched" fallback card.
export function coordinateText(lat: number, lon: number): string {
  const f = (v: number, pos: string, neg: string): string => {
    const a = Math.abs(v);
    const d = Math.floor(a);
    const minutesFull = (a - d) * 60;
    const m = Math.floor(minutesFull);
    const s = Math.round((minutesFull - m) * 60);
    return `${d}°${padZero(m, 2)}'${padZero(s, 2)}"${v < 0 ? neg : pos}`;
  };
  return `${f(lat, 'N', 'S')} ${f(lon, 'E', 'W')}`;
}
