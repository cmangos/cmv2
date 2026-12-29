// The accounts of the players, as the login service tells them (account.list, account.show, ban.list).
import type { Tone } from '../map/model.ts';
import { duration } from '../lib/format.ts';
import { t } from '../lib/i18n.svelte.ts';

export interface Row {
  id: number;
  name: string;
  gm: number;
  clients: string[];
  locked: boolean;
  totp: boolean;
  banned: boolean;
  muted: boolean;
  last_logon_at: number | null;
}
// Of one in the trash.
export interface Trashed {
  deleted_at: number;
  erase_at: number;
  erasing: boolean; // it cannot be given back any more
  still_there?: string; // why it is not gone yet
  characters: number | null; // null: not known now
}
export type TrashRow = Row & Trashed;
export interface Ban {
  id?: number;
  created_at: number;
  expires_at: number | null; // null: for good
  author: string;
  reason: string;
}
export interface Account extends Omit<Row, 'last_logon_at'>, Partial<Omit<Trashed, 'characters'>> {
  characters: number | null;
  trash_days?: number; // of one that is not there
  email: string;
  created_at: number;
  locked_ip: string;
  mute_until: number | null;
  failed_logins: number;
  bans: Ban[];
  last_logon: { at: number; ip: string } | null;
}
export interface AddressBan extends Ban {
  ip: string;
}

export const filters = ['all', 'gm', 'banned', 'trash', 'ips'] as const;
export type Filter = (typeof filters)[number];
export const ban_times = ['1h', '1d', '3d', '7d', '30d', 'permanent'] as const;
export const mute_times = ['off', '30m', '2h', '1d', '7d'] as const;
export const clients: [string, string][] = [['classic', '1.12.1'], ['tbc', '2.4.3'], ['wotlk', '3.3.5a']];

export const clientsOf = (words: string[]) =>
  words.includes('any') ? t('player.clients.any') : words.map((word) => clients.find(([key]) => key === word)?.[1] ?? word).join(', ');
export const roleOf = (gm: number) => (gm > 0 ? t('player.gm', { level: gm }) : t('player.player'));

export function howIs(one: { banned: boolean; muted: boolean; locked: boolean; deleted_at?: number; erasing?: boolean }): { tone: Tone; state: string } {
  if (one.deleted_at) return one.erasing ? { tone: 'bad', state: 'trash.erasing' } : { tone: 'warn', state: 'trash.in' };
  if (one.banned) return { tone: 'bad', state: 'player.banned' };
  if (one.muted) return { tone: 'warn', state: 'player.muted' };
  return one.locked ? { tone: 'busy', state: 'player.locked' } : { tone: 'ok', state: 'player.active' };
}

export const charactersOf = (many: number | null) =>
  many === null ? t('trash.characters.unknown') : many === 0 ? t('trash.characters.none') : many === 1 ? t('trash.characters.one') : t('trash.characters.many', { count: String(many) });
// "28 d 4 h": before it is erased.
export const timeLeft = (one: { erase_at?: number }) => duration(Math.max(0, (one.erase_at ?? 0) - Date.now() / 1000));

const seconds: Record<string, number> = { m: 60, h: 3600, d: 86400 };
export function timeName(time: string): string {
  if (time === 'permanent') return t('player.for_good');
  if (time === 'off') return t('player.mute.off');
  return duration(Number(time.slice(0, -1)) * seconds[time.slice(-1)]!);
}
