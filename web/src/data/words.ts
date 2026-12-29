// The numbers of the game, in words. One that has no word here is shown as a number: the lists of the game are long.
import { count, duration, none } from '../lib/format.ts';
import { has, language, t } from '../lib/i18n.svelte.ts';
import type { Row, Spell } from './game.svelte.ts';

const word = (key: string) => (has(key) ? t(key) : '');
export const number = (value: number) => value.toLocaleString(language.code, { maximumFractionDigits: 2 });

export const schools = ['physical', 'holy', 'fire', 'nature', 'frost', 'shadow', 'arcane'] as const;
export const schoolsOf = (mask: number) => schools.filter((_, bit) => mask & (1 << bit));
export const schoolNames = (mask: number) => schoolsOf(mask).map((one) => t(`school.${one}`)).join(', ') || none;
export const effectName = (id: number) => word(`effect.${id}`) || t('data.effect', { id });
export const auraName = (id: number) => word(`aura.${id}`) || t('data.aura', { id });
export const targetName = (id: number) => word(`target.${id}`);
export const slotName = (id: number) => word(`slot.${id}`);
export const wornName = (place: number) => word(`worn.${place}`);
export const sexName = (sex: number | undefined) => (sex === undefined ? '' : word(`sex.${sex}`));

export const time = (ms: number) => (ms < 60_000 ? `${number(ms / 1000)} ${t('unit.sec')}` : duration(ms / 1000));
export function costOf(spell: Spell): string {
  // Rage and runic power are counted by tenths.
  const cost = spell.power === 1 || spell.power === 6 ? spell.cost / 10 : spell.cost;
  const power = word(`power.${spell.power}`);
  const parts = [cost ? `${count(cost)} ${power}` : '', spell.cost_percent ? t('power.percent', { count: spell.cost_percent, power }) : ''].filter(Boolean);
  return parts.join(' + ') || t('data.free');
}

// From how much on, the best one first.
const standings: [number, string][] = [[42000, 'exalted'], [21000, 'revered'], [9000, 'honored'], [3000, 'friendly'], [0, 'neutral'], [-3000, 'unfriendly'], [-6000, 'hostile'], [-42001, 'hated']];
export const standingOf = (points: number) => word(`standing.${(standings.find(([from]) => points >= from) ?? standings.at(-1)!)[1]}`);

// The second line of a row.
export function detailOf(kind: string, row: Row): string {
  if (kind === 'spells') return row.rank ?? '';
  if (kind === 'items') return [row.class_name, row.sort, slotName(row.slot ?? 0)].filter(Boolean).join(' · ');
  if (kind === 'creatures') return row.race ? `${row.race}, ${sexName(row.sex)}` : (row.skin ?? '');
  if (kind === 'zones') return [row.parent ?? row.map, row.type ? word(`map.${row.type}`) : '', row.places ? t('data.places', { count: row.places }) : ''].filter(Boolean).join(' · ');
  return [row.parent, row.reputation ? t('data.reputation') : ''].filter(Boolean).join(' · ');
}
export const nameOf = (kind: string, row: { id: number; name?: string }) => row.name || t(kind === 'items' ? 'data.item' : 'data.unnamed', { id: row.id });
