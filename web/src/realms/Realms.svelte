<script lang="ts">
  // Every realm, and what can be done with it; or the one the address names.
  import { count, none } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { t } from '../lib/i18n.svelte.ts';
  import Engine from '../map/Engine.svelte';
  import State from '../map/State.svelte';
  import type { ServerMap } from '../map/types.ts';
  import { colors, engineOf, howIs, typeOf, versions } from './model.ts';
  import { href, place } from './place.svelte.ts';
  import RealmActs from './RealmActs.svelte';
  import RealmDialog from './RealmDialog.svelte';
  import RealmPage from './RealmPage.svelte';
  import Rules from './Rules.svelte';

  let { map, live, making = $bindable() }: { map: ServerMap; live: boolean; making: boolean } = $props();

  // Without login, nothing can be changed, and what is shown may be old.
  const can = $derived(live && map.services.some((one) => one.name === 'login' && one.answer === 'fresh'));

  const chosen = $derived(map.realms?.find((one) => one.realm === place.realm));
</script>

{#if !map.realms}
  <p class="splash" role="status">{t('realm.unknown')}</p>
{:else if place.realm && !chosen}
  <div class="panel empty"><p>{t('world.no_realm')}</p><a class="chip" href="#realms">{t('nav.realms')}</a></div>
{:else if chosen}
  {#key `${chosen.realm} ${chosen.expansion}`}<RealmPage realm={chosen} {map} {live} {can} />{/key}
{:else if place.view === 'rules' || place.view === 'advanced'}
  <a class="back" href="#realms"><Icon of="back" size={18} />{t('nav.realms')}</a>
  <header class="every items"><span class="tile"><Icon of="rules" size={28} /></span><div><h2>{t('rules.every')}</h2><span>{t('rules.every.help')}</span></div></header>
  <nav class="views" aria-label={t('rules.every')}>
    {#each ['rules', 'advanced'] as const as one (one)}
      <a href={href({ realm: 0, view: one })} aria-current={place.view === one ? 'page' : undefined}><Icon of={one === 'rules' ? 'rules' : 'cast'} size={19} />{t(`world.view.${one}`)}</a>
    {/each}
  </nav>
  <Rules realms={map.realms} realm={0} {can} advanced={place.view === 'advanced'} />
{:else if map.realms.length === 0}
  <div class="panel empty">
    <span class="tile supervisor"><Icon of="realms" size={30} /></span>
    <p>{t('realm.none')}</p>
    <button class="primary" disabled={!can} onclick={() => (making = true)}><Icon of="add" size={18} />{t('realm.new')}</button>
  </div>
{:else}
  <a class="chip rules" href={href({ realm: 0, view: 'rules' })}><Icon of="rules" size={18} />{t('rules.every')}</a>
  <div class={["realms", { stale: !live }]}>
    {#each map.realms as realm (realm.realm)}
      {const how = $derived(howIs(realm))}
      {const engine = $derived(engineOf(map, realm))}
      <article class="realm {colors[realm.expansion ?? 2]}" aria-label={realm.name}>
        <header>
          <span class="tile"><Icon of="realms" size={24} /></span>
          <div><h2><a href={href({ realm: realm.realm })}>{realm.name}</a></h2><span>{versions[realm.expansion ?? 2]} · {typeOf(realm)}</span></div>
          <State tone={how.tone} state={how.state} />
        </header>
        <div class="body">
          <div class="load"><b>{t('realm.players', { count: count(realm.players) })}</b><span class="muted">{realm.max_players ? t('realm.at_most', { count: count(realm.max_players) }) : t('realm.no_limit')}</span></div>
          <div class="gauge"><i style:width="{realm.max_players ? Math.min(100, ((realm.players ?? 0) / realm.max_players) * 100) : 0}%"></i></div>
          <dl>
            <dt>{t('realm.address')}</dt><dd class="mono">{realm.address}{#if realm.address.startsWith('127.')}<small>{t('realm.local')}</small>{/if}</dd>
            <dt>{t('realm.database')}</dt><dd>{#if engine}<Engine of={engine} />{:else}{none}{/if}</dd>
            <dt>{t('realm.state')}</dt><dd>{t(`mark.${realm.state ?? 'normal'}`)}</dd>
            {#if realm.allowed_security}<dt>{t('realm.who')}</dt><dd>{t('who.level', { level: realm.allowed_security })}</dd>{/if}
          </dl>
          {#if realm.why_not}<p class="why mono">{realm.why_not}</p>{/if}
          <div class="do"><RealmActs {realm} {can} /></div>
        </div>
      </article>
    {/each}
  </div>
{/if}

{#if making}<RealmDialog realm={null} onclose={() => (making = false)} />{/if}

<style>
  .realms { display: grid; grid-template-columns: repeat(auto-fill, minmax(min(380px, 100%), 1fr)); gap: 16px; }
  .stale { filter: saturate(0.15); opacity: 0.6; }
  .realm { position: relative; display: flex; flex-direction: column; background: var(--surface); border: 1px solid var(--line); border-radius: 16px; overflow: hidden; }
  header { display: flex; align-items: center; gap: 14px; padding: 18px; background: linear-gradient(120deg, color-mix(in srgb, var(--own) 30%, var(--surface)), var(--surface) 75%); }
  header > div { flex: 1; min-width: 0; color: var(--text-2); }
  h2 { font-size: 21px; line-height: 1.2; margin: 0; color: var(--text); overflow-wrap: anywhere; }
  /* The whole box opens the realm; its buttons are over that. */
  h2 a { color: inherit; text-decoration: none; }
  h2 a::after { content: ''; position: absolute; inset: 0; border-radius: 16px; }
  h2 a:focus-visible { outline: none; }
  h2 a:focus-visible::after { outline: 2px solid var(--focus); outline-offset: -2px; }
  .realm:hover { border-color: var(--own); }
  .body { flex: 1; display: flex; flex-direction: column; padding: 14px 18px 18px; }
  .load { display: flex; justify-content: space-between; gap: 12px; }
  .gauge { height: 10px; margin: 6px 0 14px; border-radius: 5px; background: var(--surface-hover); overflow: hidden; }
  .gauge i { display: block; height: 100%; background: var(--own); }
  dl { display: grid; grid-template-columns: auto minmax(0, 1fr); gap: 7px 14px; margin: 0 0 16px; font-size: 15px; }
  dt { color: var(--muted); }
  dd { margin: 0; text-align: right; font-weight: 600; overflow-wrap: anywhere; }
  dd.mono { font-size: 14px; }
  dd small { display: block; font: 500 13px var(--sans); color: var(--muted); }
  .why { margin: 0 0 14px; font-size: 13.5px; color: var(--text-2); overflow-wrap: anywhere; }
  .do { position: relative; z-index: 1; align-self: flex-start; margin-top: auto; }
  .views { display: flex; flex-wrap: wrap; gap: 6px; border-bottom: 1px solid var(--line); }
  .views a { display: flex; align-items: center; gap: 9px; padding: 10px 16px; border-bottom: 3px solid transparent; color: var(--muted); font-weight: 650; text-decoration: none; }
  .views a[aria-current] { color: var(--text); border-color: var(--accent); }
  .rules { justify-self: start; display: inline-flex; align-items: center; gap: 8px; }
  .back { justify-self: start; display: inline-flex; align-items: center; gap: 8px; color: var(--muted); font-weight: 600; text-decoration: none; }
  .back:hover { color: var(--text); }
  .every { padding: 0; background: none; }
  .every .tile { width: 54px; height: 54px; }
  .every h2 { font-size: 26px; }
  .empty { display: grid; justify-items: center; gap: 14px; padding: 60px 24px; text-align: center; }
  .empty p { margin: 0; max-width: 46ch; }
</style>
