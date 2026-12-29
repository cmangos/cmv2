// Numbers and dates, in the language of the page. What is not known is a dash, never a zero.
import { language, t } from './i18n.svelte.ts';

export const none = '–';

export function count(value: number | undefined): string {
  return value === undefined ? none : value.toLocaleString(language.code);
}

export function memory(kb: number | undefined): string {
  if (kb === undefined) return none;
  const show = (value: number, digits: number) => value.toLocaleString(language.code, { maximumFractionDigits: digits });
  if (kb >= 1024 * 1024) return `${show(kb / 1024 / 1024, 1)} ${t('unit.gb')}`;
  return kb >= 1024 ? `${show(kb / 1024, 0)} ${t('unit.mb')}` : `${show(kb, 0)} ${t('unit.kb')}`;
}

// The two largest units: "3 d 4 h", "12 min 5 s".
export function duration(seconds: number | undefined): string {
  if (seconds === undefined) return none;
  const parts: [number, string][] = [
    [Math.floor(seconds / 86400), t('unit.day')],
    [Math.floor(seconds / 3600) % 24, t('unit.hour')],
    [Math.floor(seconds / 60) % 60, t('unit.min')],
    [Math.floor(seconds) % 60, t('unit.sec')],
  ];
  const from = parts.findIndex(([value]) => value > 0);
  if (from < 0) return `0 ${t('unit.sec')}`;
  return parts
    .slice(from, from + 2)
    .filter(([value]) => value > 0)
    .map(([value, unit]) => `${value} ${unit}`)
    .join(' ');
}

export function micros(us: number | undefined): string {
  if (us === undefined) return none;
  const show = (value: number) => value.toLocaleString(language.code, { maximumSignificantDigits: 2 });
  return us >= 1000 ? `${show(us / 1000)} ms` : `${show(us)} µs`;
}

export function when(unix: number | undefined): string {
  if (!unix) return none;
  return new Date(unix * 1000).toLocaleString(language.code, { dateStyle: 'short', timeStyle: 'medium' });
}

export function clock(ms: number): string {
  return new Date(ms).toLocaleTimeString(language.code);
}

// "12 minutes ago", "yesterday"; the date once it is old.
export function ago(unix: number | null | undefined, now = Date.now()): string {
  if (!unix) return none;
  const seconds = Math.max(0, now / 1000 - unix);
  const words = new Intl.RelativeTimeFormat(language.code, { numeric: 'auto' });
  if (seconds < 60) return words.format(0, 'second');
  if (seconds < 3600) return words.format(-Math.floor(seconds / 60), 'minute');
  if (seconds < 86400) return words.format(-Math.floor(seconds / 3600), 'hour');
  if (seconds < 7 * 86400) return words.format(-Math.floor(seconds / 86400), 'day');
  return day(unix);
}

export function day(unix: number | undefined): string {
  return unix ? new Date(unix * 1000).toLocaleDateString(language.code, { dateStyle: 'medium' }) : none;
}
