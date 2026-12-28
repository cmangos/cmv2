<script lang="ts">
  // Every realm, and what can be done with it.
  import Confirm from '../lib/Confirm.svelte';
  import { count, none } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { t } from '../lib/i18n.svelte.ts';
  import { order, type Args } from '../lib/orders.svelte.ts';
  import Engine from '../map/Engine.svelte';
  import State from '../map/State.svelte';
  import type { RealmInfo, ServerMap } from '../map/types.ts';
  import { engineOf, howIs, types, versions } from './model.ts';
  import RealmDialog from './RealmDialog.svelte';

  let { map, live, making = $bindable() }: { map: ServerMap; live: boolean; making: boolean } = $props();

  let edited = $state<RealmInfo | null>(null);
  let closing = $state<RealmInfo | null>(null);
  let busy = $state(0); // the realm that is being changed
  // Without login, nothing can be changed, and what is shown may be old.
  const can = $derived(live && map.services.some((one) => one.name === 'login' && one.answer === 'fresh'));

  async function set(realm: RealmInfo, args: Args, done: 'opened' | 'closed' | 'locked' | 'unlocked') {
    busy = realm.realm;
    await order('realm.set', { realm: String(realm.realm), ...args }, `order.realm.${done}`, { name: realm.name ?? '' });
    busy = 0;
  }
  const typeOf = (realm: RealmInfo) => { const type = types[realm.type ?? 0]; return type ? t(`type.${type}`) : String(realm.type); };
  const colors = ['store', 'supervisor', 'login']; // one for each version of the game
</script>

{#if !map.realms}
  <p class="splash" role="status">{t('realm.unknown')}</p>
{:else if map.realms.length === 0}
  <div class="panel empty">
    <span class="tile supervisor"><Icon of="realms" size={30} /></span>
    <p>{t('realm.none')}</p>
    <button class="primary" disabled={!can} onclick={() => (making = true)}><Icon of="add" size={18} />{t('realm.new')}</button>
  </div>
{:else}
  <div class={["realms", { stale: !live }]}>
    {#each map.realms as realm (realm.realm)}
      {const how = $derived(howIs(realm))}
      {const engine = $derived(engineOf(map, realm))}
      {const wait = $derived(!can || busy === realm.realm)}
      <article class="realm {colors[realm.expansion ?? 2]}" aria-label={realm.name}>
        <header>
          <span class="tile"><Icon of="realms" size={24} /></span>
          <div><h2>{realm.name}</h2><span>{versions[realm.expansion ?? 2]} · {typeOf(realm)}</span></div>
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
          <div class="acts">
            <button disabled={wait} onclick={() => (edited = realm)}><Icon of="edit" size={17} />{t('do.edit')}</button>
            {#if realm.open}
              {#if realm.state === 'locked'}<button disabled={wait} onclick={() => set(realm, { state: 'normal' }, 'unlocked')}><Icon of="unlock" size={17} />{t('do.unlock')}</button>
              {:else}<button disabled={wait} onclick={() => set(realm, { state: 'locked' }, 'locked')}><Icon of="lock" size={17} />{t('do.lock')}</button>{/if}
              <button class="red" disabled={wait} onclick={() => (closing = realm)}><Icon of="stop" size={17} />{t('do.close')}</button>
            {:else}
              <button class="primary" disabled={wait} onclick={() => set(realm, { online: true }, 'opened')}><Icon of="start" size={17} />{t('do.open')}</button>
            {/if}
          </div>
        </div>
      </article>
    {/each}
  </div>
{/if}

{#if making || edited}
  <RealmDialog
    realm={edited}
    onclose={() => {
      making = false;
      edited = null;
    }}
  />
{/if}
{#if closing}
  {const realm = $derived(closing)}
  <Confirm
    title={t('ask.close', { name: realm.name ?? '' })}
    text={t('ask.close.text')}
    action={t('do.close')}
    red
    onanswer={(yes) => {
      const which = realm;
      closing = null;
      if (yes) void set(which, { online: false }, 'closed');
    }}
  />
{/if}

<style>
  .realms { display: grid; grid-template-columns: repeat(auto-fill, minmax(min(380px, 100%), 1fr)); gap: 16px; }
  .stale { filter: saturate(0.15); opacity: 0.6; }
  .realm { display: flex; flex-direction: column; background: var(--surface); border: 1px solid var(--line); border-radius: 16px; overflow: hidden; }
  header { display: flex; align-items: center; gap: 14px; padding: 18px; background: linear-gradient(120deg, color-mix(in srgb, var(--own) 30%, var(--surface)), var(--surface) 75%); }
  header > div { flex: 1; min-width: 0; color: var(--text-2); }
  h2 { font-size: 21px; line-height: 1.2; margin: 0; color: var(--text); overflow-wrap: anywhere; }
  .tile { width: 46px; height: 46px; border-radius: 12px; display: grid; place-items: center; flex: none; color: var(--own); background: color-mix(in srgb, var(--own) 20%, transparent); }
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
  .acts { margin-top: auto; }
  .acts button { padding: 8px 10px; gap: 7px; font-size: 15px; }
  .empty { display: grid; justify-items: center; gap: 14px; padding: 60px 24px; text-align: center; }
  .empty p { margin: 0; max-width: 46ch; }
</style>
