// The rules of the game as `rule.list` gives them, for a realm or for all (0), and what the page makes of them.
import { language, t, has } from '../lib/i18n.svelte.ts';

export interface Change {
  by: string; // "administrator cyb": who, then its name
  sets?: number | string;
  'multiplies by'?: number | string;
  at: number;
  realm?: number; // none: for all of them
}
export interface Rule {
  name: string;
  value: number | string; // in force
  original: number | string;
  min: number | string;
  max: number | string;
  unit: string;
  description: string;
  changes: Change[];
}

export const groupOf = (rule: Rule) => rule.name.split('.')[0]!;
const colors: Record<string, string> = { xp: 'items', regen: 'map', power: 'relay', combat: 'web', cast: 'items', proc: 'items', fall: 'clients', death: 'factions', sight: 'login', chat: 'supervisor', duel: 'social', logout: 'store', weather: 'map', flight: 'clients', mail: 'social' };
export const colorOf = (group: string) => colors[group] ?? 'web';
export const known = (group: string) => group in colors;
export const iconOf = (group: string) => (group === 'power' ? 'rage' : group === 'proc' ? 'cast' : known(group) ? group : 'rules'); // that of a power button is another one
// In the order of the page; those it does not know, at its end.
export const rank = (group: string) => (known(group) ? Object.keys(colors).indexOf(group) : 99);

// What the administrators set there, if they did. `realm` 0: for all of them.
export const setOn = (rule: Rule, realm: number) => rule.changes.find((one) => one.by.startsWith('administrator ') && one.sets !== undefined && (one.realm ?? 0) === realm);
// Mods and events, that count there.
export const others = (rule: Rule, realm: number) => rule.changes.filter((one) => !one.by.startsWith('administrator ') && (one.realm === undefined || one.realm === realm));
// What it is when this realm has nothing of its own.
export const inherited = (rule: Rule, realm: number) => Number((realm ? setOn(rule, 0)?.sets : undefined) ?? rule.original);
export const mine = (rule: Rule, realm: number) => Number(setOn(rule, realm)?.sets ?? inherited(rule, realm));
export const differs = (rule: Rule) => Number(rule.value) !== Number(rule.original);

export const shown = (value: number | string) => Number(value).toLocaleString(language.code, { maximumFractionDigits: 2, useGrouping: false });
// As it is typed: with a comma or a point; NaN: no number.
export const typed = (text: string) => (/^\s*\d+([.,]\d+)?\s*$/.test(text) ? Number(text.replace(',', '.')) : NaN);
export const stepOf = (rule: Rule) => (rule.unit === 'times' ? 0.5 : rule.unit === 'model' ? 1 : Number(rule.original) < 1 ? 0.1 : Number(rule.original) >= 300 ? 30 : Number(rule.original) >= 40 ? 5 : 1);

// In the language of the page; a rule it does not know yet, in the words of the server.
export const titleOf = (rule: Rule) => { const key = `rule.${rule.name}`; return has(key) ? t(key) : rule.name; };
export const helpOf = (rule: Rule) => { const key = `rule.${rule.name}.help`; return has(key) ? t(key) : has(`rule.${rule.name}`) ? '' : rule.description; };
export const unitOf = (rule: Rule) => { const key = `rules.unit.${rule.unit}`; return has(key) ? t(key) : rule.unit; };
