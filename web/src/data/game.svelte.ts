// What the client says of the game, as the server reads it (GameData.h), and where one is in it: #data/wotlk/spells/133.
import { api, Refused } from '../lib/api.ts';
import { language } from '../lib/i18n.svelte.ts';
import { keep, kept } from '../lib/storage.ts';

export const versions = [['classic', '1.12.1'], ['tbc', '2.4.3'], ['wotlk', '3.3.5a']] as const;
export type Version = (typeof versions)[number][0];
export const kinds = ['spells', 'items', 'creatures', 'zones', 'factions'] as const;
export type Kind = (typeof kinds)[number];
export const tabs = [...kinds, 'talents'] as const;
export type Tab = (typeof tabs)[number];
export const filters: Record<Kind, string[]> = {
  spells: ['class', 'trade'], items: ['weapons', 'armor', 'bags', 'gems'], creatures: ['people', 'others'], zones: ['zones', 'dungeons'], factions: ['reputation'],
};

export interface VersionState {
  version: Version;
  counts?: Record<Tab, number>;
  why?: string;
  command?: string;
  no_icons?: string; // the command that makes them
  no_maps?: string;
}
export interface SpellLink { id: number; name: string; rank: string; icon: string | null }
export interface ItemLink { id: number; icon: string | null; count?: number }
export interface Named { id: number; name: string }
// A row of any list: what its kind has.
export interface Row {
  id: number;
  name?: string;
  icon?: string | null;
  rank?: string;
  class_name?: string;
  sort?: string;
  slot?: number;
  skin?: string;
  race?: string;
  sex?: number;
  type?: number;
  map?: string;
  places?: number;
  parent?: string;
  reputation?: boolean;
}
export interface Effect { effect: number; aura: number; target: number; misc: number; min: number; max: number; period_ms: number; radius: number; jumps: number; item?: ItemLink; spell?: SpellLink }
export interface Spell extends SpellLink {
  school: number; power: number; cost: number; cost_percent: number; cast_ms: number; cooldown_ms: number; range_min: number; range: number; duration_ms: number;
  dispel: string; mechanic: string; level: number; near: string; stack: number; chance: number; charges: number;
  text: string; aura_text: string; effects: Effect[]; reagents: ItemLink[]; tools: ItemLink[]; ranks: SpellLink[];
  skills: { id: number; name: string; icon: string | null; rank: number; category: number }[];
  talent?: { tree: string; class_name: string; class: number };
}
export interface Item extends ItemLink {
  class: number; class_name: string; sort: string; slot: number; look: number; made_by: SpellLink[]; used_by: SpellLink[];
  sets: { id: number; name: string; items: ItemLink[]; bonuses: (SpellLink & { pieces: number })[] }[];
}
export interface Creature {
  id: number; name: string; file: string; skins: string[]; scale: number; height: number; can_be_ridden: boolean; race?: string; sex?: number;
  wears: { place: number; look: number; icon: string | null }[]; same_model: { id: number; skin: string }[];
}
export interface Zone {
  id: number; name: string; map: string; map_id: number; type: number; level: number; players: number; parent?: Named; places: Named[];
  maps: { image: string; floor: number; width: number; height: number; pins: { kind: 'flight' | 'graveyard'; name: string; x: number; y: number }[] }[];
}
export interface Faction {
  id: number; name: string; text: string; reputation: boolean; parent?: Named; starts: { races: string[]; classes: string[]; base: number }[]; enemies: Named[]; friends: Named[];
}
export interface Talent { id: number; row: number; column: number; ranks: number[]; name: string; icon: string | null; needs?: { id: number; rank: number } }
export interface Talents { class: number; classes: Named[]; trees: { id: number; name: string; icon: string | null; talents: Talent[] }[] }

const isVersion = (text: string | undefined): text is Version => versions.some(([one]) => one === text);
function asked() {
  const [screen, version, tab, id] = location.hash.slice(1).split('/');
  const last = kept('data.version') ?? '';
  const here = screen === 'data';
  return {
    version: here && isVersion(version) ? version : isVersion(last) ? last : ('wotlk' as Version),
    tab: (here && tabs.find((one) => one === tab)) || ('spells' as Tab),
    id: here && /^\d{1,10}$/.test(id ?? '') ? Number(id) : 0,
  };
}
// Where one is: only changed by the address, which `go` changes.
export const place = $state(asked());
addEventListener('hashchange', () => {
  if (location.hash.startsWith('#data')) Object.assign(place, asked());
});
export const href = (tab: Tab, id = 0, version: Version = place.version) => `#data/${version}/${tab}${id ? `/${id}` : ''}`;
export function chooseVersion(version: Version) {
  keep('data.version', version);
  // The same thing often has the same number in another version.
  location.hash = href(place.tab, place.id, version);
}

// The state of the files: asked again now and then while some lack, for cm_extract may be at work.
export const files = $state<{ versions: VersionState[] | null }>({ versions: null });
export async function lookAtFiles() {
  files.versions = (await api.game<{ versions: VersionState[] }>({ what: 'state' })).versions;
}

// What was looked for last.
export const typed = { kind: '', text: '', only: '' };
export const askList = (version: Version, kind: Kind, text: string, only: string, offset: number) =>
  api.game<{ total: number; rows: Row[] }>({ what: 'list', version, language: language.code, kind, text, only, offset });
export const askTalents = (version: Version, of: number) => api.game<Talents>({ what: 'talents', version, language: language.code, class: of });
// Null: this version has not got it.
export async function askOne<T>(version: Version, kind: Kind, id: number): Promise<T | null> {
  try {
    return await api.game<T>({ what: 'one', version, language: language.code, kind, id });
  } catch (failure) {
    if (failure instanceof Refused && failure.code === 'not_found') return null;
    throw failure;
  }
}
