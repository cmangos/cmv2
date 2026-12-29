// A realm as the page shows it.
import { t } from '../lib/i18n.svelte.ts';
import type { Tone } from '../map/model.ts';
import type { RealmInfo, ServerMap } from '../map/types.ts';

export const versions = ['1.12.1', '2.4.3', '3.3.5a'];
export const types: Record<number, 'normal' | 'pvp' | 'rp' | 'rppvp'> = { 0: 'normal', 1: 'pvp', 6: 'rp', 8: 'rppvp' };
export const colors = ['store', 'supervisor', 'login']; // one for each version of the game
export function typeOf(realm: RealmInfo): string {
  const type = types[realm.type ?? 0];
  return type ? t(`type.${type}`) : String(realm.type);
}
export const states = ['normal', 'recommended', 'new', 'full', 'locked'] as const;

// Open to the players or not; `state`: the key of its text.
export function howIs(realm: RealmInfo): { tone: Tone; state: string } {
  if (!realm.open) return { tone: 'off', state: 'realm.closed' };
  if (!realm.online || realm.ready === false) return { tone: 'warn', state: 'realm.not_ready' };
  return realm.state === 'locked' ? { tone: 'busy', state: 'realm.locked' } : { tone: 'ok', state: 'realm.open' };
}

export const engineOf = (map: ServerMap, realm: RealmInfo) => map.databases.find((base) => base.realms?.some((one) => one.realm === realm.realm))?.engine;

// "play.example.org:8085", as the clients get it.
export function placeOf(address: string): { host: string; port: number } {
  const at = address.lastIndexOf(':');
  return { host: address.slice(0, at), port: Number(address.slice(at + 1)) };
}
