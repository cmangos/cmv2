<script lang="ts">
  // One realm: what it is, how many are there, and who, where, now.
  import { clock, count } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { t } from '../lib/i18n.svelte.ts';
  import Engine from '../map/Engine.svelte';
  import State from '../map/State.svelte';
  import type { RealmInfo, ServerMap } from '../map/types.ts';
  import { Names, versionOf } from './atlas.svelte.ts';
  import Live from './Live.svelte';
  import { colors, engineOf, howIs, typeOf, versions } from './model.ts';
  import { People } from './people.svelte.ts';
  import { href, place, views } from './place.svelte.ts';
  import Players from './Players.svelte';
  import RealmActs from './RealmActs.svelte';
  import Rules from './Rules.svelte';

  // Another realm is another page: made anew ({#key}).
  let { realm, map, live, can }: { realm: RealmInfo; map: ServerMap; live: boolean; can: boolean } = $props();
  // svelte-ignore state_referenced_locally
  const people = new People(realm.realm);
  // svelte-ignore state_referenced_locally
  const names = new Names(versionOf(realm.expansion));
  $effect(() => (live ? people.watch() : undefined));
  $effect(() => (live ? names.watch() : undefined));

  const how = $derived(howIs(realm));
  const engine = $derived(engineOf(map, realm));
  const playing = $derived(people.players ? people.total : realm.players);
  const icons = { live: 'zones', players: 'accounts', rules: 'rules', advanced: 'cast' };
  const ofRules = $derived(place.view === 'rules' || place.view === 'advanced');
</script>

<a class="back" href="#realms"><Icon of="back" size={18} />{t('nav.realms')}</a>
<header class={colors[realm.expansion ?? 2]}>
  <span class="tile"><Icon of="realms" size={28} /></span>
  <div class="who">
    <h2>{realm.name} <State tone={how.tone} state={how.state} /></h2>
    <p>{versions[realm.expansion ?? 2]} · {typeOf(realm)} · <span class="mono">{realm.address}</span> {#if engine}<Engine of={engine} />{/if}</p>
  </div>
  <RealmActs {realm} {can} />
</header>
{#if realm.why_not}<p class="why mono">{realm.why_not}</p>{/if}

<div class={['numbers', { stale: !live }]}>
  <div class="number supervisor"><span class="tile"><Icon of="accounts" size={24} /></span><div><b>{count(playing)}{#if realm.max_players}{' '}<small>/ {count(realm.max_players)}</small>{/if}</b>{t('world.playing')}{realm.max_players ? '' : ` · ${t('realm.no_limit')}`}</div></div>
  <div class="number store"><span class="tile"><Icon of="account" size={24} /></span><div><b>{count(people.characters)}</b>{t('world.characters')}</div></div>
</div>

<nav class="views" aria-label={realm.name}>
  {#each views as one (one)}
    <a href={href({ realm: realm.realm, view: one })} aria-current={place.view === one ? 'page' : undefined}><Icon of={icons[one]} size={19} />{t(`world.view.${one}`)}{#if one === 'players' && people.players}<em>{count(people.total)}</em>{/if}</a>
  {/each}
</nav>

{#if people.error && !ofRules}<div class="banner warn" role="status"><p>{people.error} {people.at ? t('world.last', { time: clock(people.at) }) : ''}</p></div>{/if}
{#if !ofRules && people.players && people.total > people.players.length}<div class="banner" role="status"><p>{t('world.too_many', { count: count(people.players.length), total: count(people.total) })}</p></div>{/if}
<div class={{ stale: !live || (!!people.error && !ofRules) }}>
  {#if ofRules}<Rules realms={map.realms ?? []} realm={realm.realm} {can} advanced={place.view === 'advanced'} />{:else if place.view === 'live'}<Live {people} {names} realm={realm.realm} {live} />{:else}<Players {people} {names} realm={realm.realm} />{/if}
</div>

<style>
  .back { justify-self: start; display: inline-flex; align-items: center; gap: 8px; color: var(--muted); font-weight: 600; text-decoration: none; }
  .back:hover { color: var(--text); }
  :is(.back, .views a):focus-visible { outline: 2px solid var(--focus); outline-offset: 2px; border-radius: 8px; }
  header { display: flex; flex-wrap: wrap; align-items: center; gap: 14px 16px; }
  .tile { width: 54px; height: 54px; }
  .who { flex: 1 1 300px; min-width: 0; }
  h2 { display: flex; flex-wrap: wrap; align-items: center; gap: 4px 14px; margin: 0; font-size: 26px; line-height: 1.2; overflow-wrap: anywhere; }
  .who p { margin: 2px 0 0; color: var(--text-2); }
  .why { margin: 0; font-size: 13.5px; color: var(--text-2); overflow-wrap: anywhere; }
  .stale { filter: saturate(0.15); opacity: 0.6; }
  .numbers { display: grid; grid-template-columns: repeat(auto-fit, minmax(min(240px, 100%), 340px)); gap: 14px; }
  .number { display: flex; align-items: center; gap: 14px; padding: 13px 18px; border-radius: 14px; background: var(--surface); color: var(--muted); font-size: 15px; }
  .number .tile { width: 46px; height: 46px; }
  .number b { display: block; font-size: 28px; line-height: 1.15; color: var(--text); }
  .number small { font-size: 16px; font-weight: 500; color: var(--muted); }
  @media (max-width: 800px) { .numbers { grid-template-columns: 1fr 1fr; gap: 10px; } .number { padding: 10px 12px; gap: 10px; font-size: 14px; } .number .tile { display: none; } }
  .views { display: flex; flex-wrap: wrap; gap: 6px; border-bottom: 1px solid var(--line); }
  .views a { display: flex; align-items: center; gap: 9px; padding: 10px 16px; border-bottom: 3px solid transparent; color: var(--muted); font-weight: 650; text-decoration: none; }
  .views a[aria-current] { color: var(--text); border-color: var(--accent); }
  .views em { font-style: normal; font-size: 13px; background: var(--surface-hover); border-radius: 20px; padding: 1px 9px; }
</style>
