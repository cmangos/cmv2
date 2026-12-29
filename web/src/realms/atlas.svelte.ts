// The painted continents and zones of a version of the game, and the names its client gives. Asked once, then again every few seconds
// while the files of cm_extract lack: it may be at work.
import { api, Refused } from '../lib/api.ts';
import { files, lookAtFiles, versions, type Version } from '../data/game.svelte.ts';
import { language, t } from '../lib/i18n.svelte.ts';
import type { Atlas, Player } from './types.ts';
import { placeOf } from './where.ts';

export const versionOf = (expansion: number | undefined): Version => versions[expansion ?? 2]![0];

export class Names {
  atlas = $state.raw<Atlas | null>(null); // null: not known, or no client.db
  missing = $state(false); // no client.db
  command = $derived(this.missing ? files.versions?.find((one) => one.version === this.version)?.command : this.atlas?.continents.length === 0 ? this.atlas.redo : undefined);
  version: Version;

  constructor(version: Version) {
    this.version = version;
  }
  // Until what it answers is called; to be called again when the language changes.
  watch(): () => void {
    const code = language.code;
    let over = false;
    let timer = 0;
    const look = async () => {
      try {
        const got = await api.game<Atlas>({ what: 'atlas', version: this.version, language: code });
        if (over) return;
        this.atlas = got;
        this.missing = false;
      } catch (failure) {
        if (over) return;
        if (failure instanceof Refused && failure.code === 'no_data') {
          this.missing = true;
          this.atlas = null;
          await lookAtFiles().catch(() => {});
        }
      }
      if (!over && !this.atlas?.continents.length) timer = window.setTimeout(look, 5000);
    };
    void look();
    return () => {
      over = true;
      clearTimeout(timer);
    };
  }

  zone = (id: number) => this.atlas?.areas[id] ?? t('world.zone', { id });
  // Where it is painted: the blood elves begin on the map of Outland, and in the Eastern Kingdoms.
  on = (one: Player) => (this.atlas && placeOf(this.atlas, one)?.continent.name) || this.map(one.map);
  map = (id: number) => this.atlas?.maps[id] ?? t('world.map', { id });
  what = (one: Pick<Player, 'race' | 'class'>) => [this.atlas?.races[one.race] ?? t('world.race', { id: one.race }), this.atlas?.classes[one.class] ?? t('world.class', { id: one.class })].join(' · ');
}
