<script lang="ts">
  // The characters of an account on one realm.
  import Confirm from '../lib/Confirm.svelte';
  import { count, day, duration, when } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { t } from '../lib/i18n.svelte.ts';
  import { order } from '../lib/orders.svelte.ts';
  import State from '../map/State.svelte';
  import type { RealmInfo } from '../map/types.ts';
  import { Names, versionOf } from '../realms/atlas.svelte.ts';
  import Badge from '../realms/Badge.svelte';
  import { colors, versions } from '../realms/model.ts';
  import { class_colors } from '../realms/people.svelte.ts';
  import { href } from '../realms/place.svelte.ts';
  import type { Character, OnRealm } from './characters.svelte.ts';
  import { moneyOf, timeLeft } from './model.ts';

  // `can`: they can be changed; not those of an account in the trash, which go or come back with it.
  let { realm, of, live, can, onchange }: { realm: RealmInfo; of: OnRealm; live: boolean; can: boolean; onchange: () => void } = $props();
  // svelte-ignore state_referenced_locally
  const names = new Names(versionOf(realm.expansion));
  $effect(() => (live ? names.watch() : undefined));

  const alive = $derived(of.characters.filter((one) => !one.deleted_at).length);
  const deleted = $derived(of.characters.length - alive);
  let asked = $state<{ what: 'kick' | 'erase'; one: Character } | null>(null);
  async function change(name: string, args: Record<string, string | number | boolean>, done: 'order.player.kicked' | 'order.char.restored' | 'order.char.erased', one: Character) {
    await order(name, { realm: realm.realm, ...args }, done, { name: one.name });
    onchange();
  }
</script>

<section>
  <h3 class={colors[realm.expansion ?? 2]}><span class="own"><Icon of="realms" size={20} /></span><a href={href({ realm: realm.realm })}>{realm.name}</a>
    <span>{versions[realm.expansion ?? 2]}{alive ? ` · ${alive === 1 ? t('trash.characters.one') : t('trash.characters.many', { count: count(alive) })}` : ''}{deleted ? ` · ${t('char.in_trash', { count: count(deleted) })}` : ''}</span></h3>
  {#if of.error}<div class="banner warn" role="status"><p>{of.error}</p></div>{/if}
  <div class="cards">
    {#each of.characters as one (one.id)}
      <article class={{ gone: one.deleted_at }} style:--class={class_colors[one.class] ?? '#a8a2b6'}>
        <header><Badge one={{ ...one, gender: one.gender === 'female' ? 1 : 0 }} {names} />
          {#if one.deleted_at}<b class="left" title={when(one.erase_at)}>{t('char.left', { time: timeLeft(one) })}</b>{:else if one.in_world}<State tone="ok" state="char.playing" />{/if}</header>
        <dl>
          <div><dt>{t('world.where')}</dt><dd>{names.zone(one.zone)}</dd></div>
          <div><dt>{t('char.played')}</dt><dd>{duration(one.played)}</dd></div>
          <div><dt>{t('char.money')}</dt><dd>{moneyOf(one.money)}</dd></div>
          {#if one.deleted_at}<div><dt>{t('trash.deleted')}</dt><dd>{day(one.deleted_at)}</dd></div>{/if}
        </dl>
        {#if one.deleted_at && can}
          <div class="acts">
            <button onclick={() => change('char.restore', { number: one.id }, 'order.char.restored', one)}><Icon of="restore" size={16} />{t('do.restore')}</button>
            <button class="red" onclick={() => (asked = { what: 'erase', one })}><Icon of="trash" size={16} />{t('do.erase')}</button>
          </div>
        {:else if one.in_world}
          <div class="acts">
            <a class="button" href={href({ realm: realm.realm, player: one.id })}><Icon of="zones" size={16} />{t('char.map')}</a>
            <button class="red" disabled={!live} onclick={() => (asked = { what: 'kick', one })}><Icon of="logout" size={16} />{t('do.kick')}</button>
          </div>
        {/if}
      </article>
    {/each}
  </div>
</section>

{#if asked}
  {const { what, one } = $derived(asked)}
  <Confirm title={t(`ask.${what}`, { name: one.name })} text={t(what === 'kick' ? 'ask.kick.text' : 'ask.char.erase.text')} action={t(`do.${what}`)} red word={what === 'erase' ? one.name : ''}
    onanswer={(yes) => {
      const now = { what, one };
      asked = null;
      if (yes) void (now.what === 'kick' ? change('player.kick', { character: String(now.one.id) }, 'order.player.kicked', now.one) : change('char.erase', { number: now.one.id, yes: true }, 'order.char.erased', now.one));
    }} />
{/if}

<style>
  h3 { display: flex; flex-wrap: wrap; align-items: center; gap: 4px 10px; margin: 0 0 10px; font-size: 18px; }
  h3 a { color: inherit; text-decoration: none; }
  h3 a:hover { text-decoration: underline; }
  h3 span { color: var(--muted); font-size: 15px; font-weight: 500; }
  h3 .own { display: inline-flex; color: var(--own); }
  .cards { display: grid; grid-template-columns: repeat(auto-fill, minmax(min(330px, 100%), 1fr)); gap: 12px; }
  article { display: flex; flex-direction: column; gap: 10px; padding: 14px 16px; border: 1px solid var(--line); border-left: 4px solid var(--class); border-radius: 14px; background: var(--surface); }
  header { display: flex; align-items: center; justify-content: space-between; gap: 10px; }
  .left { color: var(--warn); font-size: 14px; white-space: nowrap; }
  dl { display: flex; flex-wrap: wrap; gap: 2px 18px; margin: 0; font-size: 14.5px; }
  dl div { display: flex; gap: 6px; }
  dt { color: var(--muted); }
  dd { margin: 0; font-weight: 600; color: var(--text-2); }
  .gone { border-style: dashed; border-left-style: solid; }
  .gone :global(.who), .gone dl { opacity: 0.65; }
  .acts { margin-top: auto; padding-top: 10px; border-top: 1px solid var(--line); }
  .acts :is(button, .button) { display: inline-flex; align-items: center; gap: 7px; padding: 6px 11px; font-size: 14.5px; font-weight: 600; }
  .button { border: 1px solid var(--line-strong); border-radius: 9px; color: inherit; text-decoration: none; }
  .button:hover { background: var(--surface-hover); }
  .button:focus-visible { outline: 2px solid var(--focus); outline-offset: 2px; }
</style>
