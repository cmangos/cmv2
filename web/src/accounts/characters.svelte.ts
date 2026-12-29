// The characters of an account on each realm, those that were deleted too, as the store tells them (char.list).
import { api } from '../lib/api.ts';
import { whyNot } from '../lib/orders.svelte.ts';

export interface Character {
  id: number;
  name: string;
  level: number;
  race: number;
  class: number;
  gender: 'male' | 'female';
  money: number;
  played: number;
  zone: number;
  in_world: boolean;
  deleted_at?: number;
  erase_at?: number;
}
export interface OnRealm {
  characters: Character[]; // the deleted ones last
  error: string;
}

const most = 100; // of an account on a realm

export class Characters {
  on = $state.raw<Record<number, OnRealm>>({});
  alive = $derived(Object.values(this.on).flatMap((one) => one.characters.filter((character) => !character.deleted_at)));
  realms = $derived(Object.values(this.on).filter((one) => one.characters.some((character) => !character.deleted_at)).length);
  known = $derived(Object.values(this.on).length > 0 && Object.values(this.on).every((one) => !one.error)); // all of them
  #turn = 0;

  // Those of a realm that does not answer stay as they were, and it is said why.
  async look(account: number, realms: number[]) {
    const mine = ++this.#turn;
    const found = await Promise.all(realms.map(async (realm): Promise<[number, OnRealm]> => {
      try {
        const ask = (deleted: boolean) => api.order<{ characters: Character[] }>('char.list', { realm, account, deleted, limit: most });
        const [alive, deleted] = await Promise.all([ask(false), ask(true)]);
        return [realm, { characters: [...alive.characters, ...deleted.characters], error: '' }];
      } catch (failure) {
        return [realm, { characters: this.on[realm]?.characters ?? [], error: whyNot(failure) }];
      }
    }));
    if (mine === this.#turn) this.on = Object.fromEntries(found);
  }
}
