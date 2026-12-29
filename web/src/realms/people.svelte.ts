// Who plays in a realm, asked for as long as somebody looks at it, and not when its page is hidden behind another. All about them now
// and then, and as soon as one is not known; only their places in between.
import { api, Refused } from '../lib/api.ts';
import { t } from '../lib/i18n.svelte.ts';
import { whyNot } from '../lib/orders.svelte.ts';
import type { Player, PlayerList, Spot } from './types.ts';

const every = 2000;
const whole_every = 15; // of these
const characters_every = 30_000;

export class People {
  players = $state.raw<Player[] | null>(null); // null: not known yet
  total = $state(0); // more than `players` when there are too many to give
  characters = $state<number>(); // of the realm, played or not
  at = $state(0); // when this was so
  error = $state('');
  #realm: number;
  #timer = 0;
  #turn = 0;
  #looking = false;

  constructor(realm: number) {
    this.#realm = realm;
  }

  // Until what it answers is called.
  watch(): () => void {
    const seen = () => {
      clearTimeout(this.#timer);
      this.#looking = !document.hidden;
      if (this.#looking) void this.#look(true);
    };
    const count = async () => {
      if (!document.hidden) this.characters = await api.order<{ characters: number }>('char.count', { realm: this.#realm }).then((one) => one.characters, () => undefined);
    };
    document.addEventListener('visibilitychange', seen);
    const counts = setInterval(count, characters_every);
    void count();
    seen();
    return () => {
      document.removeEventListener('visibilitychange', seen);
      clearInterval(counts);
      clearTimeout(this.#timer);
      this.#looking = false;
      this.#turn++;
    };
  }
  // Something was done: now, not in two seconds.
  hurry() {
    clearTimeout(this.#timer);
    if (this.#looking) void this.#look(true);
  }

  async #look(whole: boolean, round = 0) {
    const mine = ++this.#turn;
    let unknown = false;
    try {
      if (whole) this.#take(await api.order<PlayerList>('player.list', { realm: this.#realm }), mine);
      else {
        const now = await api.order<{ players: Spot[]; total: number }>('player.list', { realm: this.#realm, brief: true });
        if (mine !== this.#turn) return;
        const known = new Map(this.players?.map((one) => [one.id, one]));
        unknown = now.players.some((one) => !known.has(one.id));
        this.#take({ total: now.total, players: now.players.flatMap((spot) => { const one = known.get(spot.id); return one ? [{ ...one, ...spot }] : []; }) }, mine);
      }
      if (mine === this.#turn) this.error = '';
    } catch (failure) {
      if (mine !== this.#turn) return;
      // A realm that is closed has no world: nobody is in it.
      if (failure instanceof Refused && failure.code === 'not_found') this.#take({ players: [], total: 0 }, mine);
      else this.error = failure instanceof Refused && failure.code === 'unavailable' ? t('world.away') : whyNot(failure);
      whole = false;
      unknown = true;
    }
    if (mine !== this.#turn || !this.#looking) return;
    const next = unknown ? 0 : (round + 1) % whole_every;
    this.#timer = window.setTimeout(() => void this.#look(next === 0, next), every);
  }
  #take(list: PlayerList, mine: number) {
    if (mine !== this.#turn) return;
    this.players = list.players;
    this.total = list.total;
    this.at = Date.now();
  }
}

export const alliance = [1, 3, 4, 7, 11];
// As the client paints them, a little lighter for the dark ones.
export const class_colors: Record<number, string> = {
  1: '#d2a97c', 2: '#f48cba', 3: '#aad372', 4: '#fff468', 5: '#f4f2f8', 6: '#ef5a6f', 7: '#4ea1ff', 8: '#3fc7eb', 9: '#9d9ef5', 11: '#ff9540',
};
