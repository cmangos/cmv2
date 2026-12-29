<script lang="ts">
  // The accounts of the players: found, looked at, changed; and the addresses that may not come in.
  import { api } from '../lib/api.ts';
  import Confirm from '../lib/Confirm.svelte';
  import { ago, count, when } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { t, type Key } from '../lib/i18n.svelte.ts';
  import { order, whyNot } from '../lib/orders.svelte.ts';
  import Pick from '../lib/Pick.svelte';
  import State from '../map/State.svelte';
  import type { ServerMap } from '../map/types.ts';
  import AccountDialog, { type What } from './AccountDialog.svelte';
  import { ban_times, clientsOf, filters, howIs, roleOf, timeName, type Account, type AddressBan, type Filter, type Row } from './model.ts';
  import Side from './Side.svelte';

  let { map, live, making = $bindable() }: { map: ServerMap; live: boolean; making: boolean } = $props();
  const can = $derived(live && map.services.some((one) => one.name === 'login' && one.answer === 'fresh'));

  const page = 100;
  let filter = $state<Filter>('all');
  let text = $state('');
  let rows = $state<Row[] | null>(null);
  let total = $state(0);
  let ips = $state<AddressBan[] | null>(null);
  let error = $state('');
  let account = $state<Account | null>(null);
  let chosen = $state('');
  let what = $state<What | null>(null);
  let removing = $state(false); // the authenticator
  let turn = 0; // the answer of an older question is not looked at

  async function look(more = false) {
    const mine = ++turn;
    try {
      if (filter === 'ips') {
        const got = await api.order<{ ips: AddressBan[] }>('ban.list', { kind: 'ip' });
        if (mine === turn) ips = got.ips;
      } else {
        const got = await api.order<{ total: number; accounts: Row[] }>('account.list', {
          limit: page, offset: more ? (rows?.length ?? 0) : 0, only: filter, ...(text.trim() ? { pattern: text.trim() } : {}),
        });
        if (mine !== turn) return;
        const known = new Set(more ? rows?.map((one) => one.id) : []);
        rows = [...(more ? (rows ?? []) : []), ...got.accounts.filter((one) => !known.has(one.id))];
        total = got.total;
      }
      error = '';
    } catch (failure) {
      if (mine === turn) error = whyNot(failure);
    }
  }
  async function show(name: string) {
    chosen = name;
    try {
      const got = await api.order<Account>('account.show', { name });
      if (chosen === name) account = got;
    } catch (failure) {
      if (chosen === name) error = whyNot(failure);
    }
  }
  function again() {
    void look();
    if (chosen) void show(chosen);
  }

  // Looked for a little after the last letter; at once when the service comes back.
  $effect(() => {
    void filter;
    void text;
    if (!can) return;
    const timer = setTimeout(() => void look(), rows === null ? 0 : 200);
    return () => clearTimeout(timer);
  });

  const ban = $state({ ip: '', duration: '1d' as string, reason: '' });
  async function banAddress(event: SubmitEvent) {
    event.preventDefault();
    const ip = ban.ip.trim();
    if (await order('ban.ip', { ip, duration: ban.duration, ...(ban.reason.trim() ? { reason: ban.reason.trim() } : {}) }, 'order.player.banned', { name: ip })) {
      ban.ip = '';
      ban.reason = '';
      void look();
    }
  }
  async function lift(kind: 'account' | 'ip', target: string) {
    if (await order('ban.lift', { kind, target }, 'order.player.lifted', { name: target })) again();
  }
</script>

<div class={['accounts', { stale: !live }]}>
  <div class="tools">
    <label class="search"><Icon of="search" size={19} /><input type="search" bind:value={text} placeholder={t('player.search')} aria-label={t('player.search')} maxlength="64" spellcheck="false" autocomplete="off" disabled={filter === 'ips'} /></label>
    <Pick label={t('player.show')} values={filters} name={(one) => t(`player.filter.${one}` as Key)} bind:value={filter} />
    {#if filter !== 'ips' && rows}<span class="muted">{total === 1 ? t('player.one') : t('player.many', { count: count(total) })}</span>{/if}
  </div>
  {#if error}<div class="banner bad" role="alert"><p>{error}</p><button disabled={!can} onclick={again}>{t('do.again')}</button></div>
  {:else if !can}<div class="banner warn" role="status"><p>{t('player.no_login')}</p></div>{/if}

  <div class="two">
    <div class="panel list">
      {#if filter === 'ips'}
        {#if ips?.length}
          <table>
            <thead><tr><th>{t('realm.address')}</th><th>{t('player.until.head')}</th><th class="far">{t('player.reason.head')}</th><th></th></tr></thead>
            <tbody>
              {#each ips as one (one.ip)}
                <tr><td class="mono"><b>{one.ip}</b></td><td>{one.expires_at === null ? t('player.for_good') : when(one.expires_at)}</td><td class="far">{one.reason}</td>
                  <td class="last"><button disabled={!can} onclick={() => lift('ip', one.ip)}>{t('do.lift')}</button></td></tr>
              {/each}
            </tbody>
          </table>
        {:else}<p class="splash">{t(ips ? 'player.no_ip' : 'player.wait')}</p>{/if}
      {:else if rows?.length}
        <table>
          <thead><tr><th>{t('login.name')}</th><th>{t('player.state')}</th><th class="far">{t('player.clients')}</th><th class="far">{t('player.role')}</th><th>{t('player.seen')}</th></tr></thead>
          <tbody>
            {#each rows as one (one.id)}
              {const how = $derived(howIs(one))}
              <tr class={{ on: one.name === chosen }} onclick={() => show(one.name)}>
                <td><button class="name" aria-pressed={one.name === chosen}>{one.name}</button>{#if one.totp}<span class="ok shield" title={t('player.authenticator')}><Icon of="authenticator" size={17} /></span>{/if}</td>
                <td><State tone={how.tone} state={how.state} /></td>
                <td class="far">{clientsOf(one.clients)}</td>
                <td class="far"><span class={['tag', { gm: one.gm > 0 }]}>{roleOf(one.gm)}</span></td>
                <td title={when(one.last_logon_at ?? 0)}>{one.last_logon_at ? ago(one.last_logon_at) : t('player.never')}</td>
              </tr>
            {/each}
          </tbody>
        </table>
        {#if rows.length < total}<button class="more" disabled={!can} onclick={() => look(true)}>{t('do.more')}</button>{/if}
      {:else}<p class="splash">{t(rows === null ? 'player.wait' : text.trim() || filter !== 'all' ? 'player.none' : 'player.empty')}</p>{/if}
    </div>

    {#if filter === 'ips'}
      <form class="panel ban" onsubmit={banAddress}>
        <h2>{t('player.ip.title')}</h2>
        <label>{t('realm.address')}<input class="mono" bind:value={ban.ip} required maxlength="64" placeholder="203.0.113.7" spellcheck="false" autocomplete="off" /></label>
        <Pick label={t('player.ban.time')} values={ban_times} name={timeName} bind:value={ban.duration} />
        <label>{t('player.reason')}<input bind:value={ban.reason} maxlength="200" autocomplete="off" /></label>
        <div class="acts"><button class="red" disabled={!can}><Icon of="ban" size={17} />{t('do.ban')}</button></div>
      </form>
    {:else if account && account.name === chosen}
      <Side {account} {can} onask={(one) => (what = one)} onlift={() => lift('account', chosen)} onauthenticator={() => (removing = true)} />
    {:else}<p class="panel muted hint">{t('player.choose')}</p>{/if}
  </div>
</div>

{#if making || what}
  <AccountDialog what={making ? 'new' : what!} account={making ? null : account}
    onclose={(name) => {
      if (making && name) chosen = name;
      making = false;
      what = null;
      if (name) again();
    }} />
{/if}
{#if removing}
  <Confirm title={t('ask.authenticator', { name: chosen })} text={t('ask.authenticator.text')} action={t('do.authenticator')} red
    onanswer={async (yes) => {
      removing = false;
      if (yes && (await order('account.totp', { name: chosen, enable: false }, 'order.player.authenticator', { name: chosen }))) again();
    }} />
{/if}

<style>
  .accounts { display: grid; gap: 14px; }
  .stale { filter: saturate(0.15); opacity: 0.6; }
  .two { display: grid; grid-template-columns: minmax(0, 1fr) 400px; gap: 16px; align-items: start; }
  .list { padding: 4px 0; overflow: hidden; }
  .more { display: block; margin: 12px auto; }
  .hint { margin: 0; }
  .shield { color: var(--tone); vertical-align: -4px; margin-left: 6px; }
  tbody tr { cursor: pointer; }
  .last { text-align: right; }
  .ban { display: grid; gap: 14px; }
  .ban h2 { margin: 0; }
  @media (max-width: 1100px) { .two { grid-template-columns: minmax(0, 1fr); } .two > :global(aside) { order: -1; } }
</style>
