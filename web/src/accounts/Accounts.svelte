<script lang="ts">
  // The accounts of the players: found, looked at, changed; and the addresses that may not come in.
  import { api } from '../lib/api.ts';
  import Confirm from '../lib/Confirm.svelte';
  import { ago, count, day, none, when } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { t, type Key } from '../lib/i18n.svelte.ts';
  import { order, whyNot } from '../lib/orders.svelte.ts';
  import Pick from '../lib/Pick.svelte';
  import State from '../map/State.svelte';
  import type { ServerMap } from '../map/types.ts';
  import AccountDialog from './AccountDialog.svelte';
  import AccountPage from './AccountPage.svelte';
  import { ban_times, charactersOf, clientsOf, filters, howIs, roleOf, timeLeft, timeName, type AddressBan, type Filter, type Row, type Trashed } from './model.ts';
  import { go, href, place } from './place.svelte.ts';

  let { map, live, making = $bindable() }: { map: ServerMap; live: boolean; making: boolean } = $props();
  const can = $derived(live && map.services.some((one) => one.name === 'login' && one.answer === 'fresh'));

  const page = 100;
  let filter = $state<Filter>('all');
  let text = $state('');
  let rows = $state<Row[] | null>(null);
  let total = $state(0);
  let counts = $state<Partial<Record<Filter, number>>>({}); // whatever is looked for
  let ips = $state<AddressBan[] | null>(null);
  let error = $state('');
  let to_empty = $state<{ accounts: number; characters: number | null }>({ accounts: 0, characters: 0 });
  let emptying = $state(false); // asked
  const trashed = $derived(filter === 'trash' ? (rows as (Row & Trashed)[] | null) : null);
  let turn = 0; // the answer of an older question is not looked at

  async function look(more = false) {
    const mine = ++turn;
    try {
      if (filter === 'ips') {
        const [got, all] = await Promise.all([api.order<{ ips: AddressBan[] }>('ban.list', { kind: 'ip' }), api.order<{ counts: typeof counts }>('account.list', { limit: 1 })]);
        if (mine === turn) [ips, counts] = [got.ips, all.counts];
      } else {
        const got = await api.order<{ total: number; counts: typeof counts; accounts: Row[]; to_empty?: typeof to_empty }>('account.list', {
          limit: page, offset: more ? (rows?.length ?? 0) : 0, only: filter, ...(text.trim() ? { pattern: text.trim() } : {}),
        });
        if (mine !== turn) return;
        const known = new Set(more ? rows?.map((one) => one.id) : []);
        rows = [...(more ? (rows ?? []) : []), ...got.accounts.filter((one) => !known.has(one.id))];
        [total, counts] = [got.total, got.counts];
        if (got.to_empty) to_empty = got.to_empty;
      }
      error = '';
    } catch (failure) {
      if (mine === turn) error = whyNot(failure);
    }
  }
  // One that leaves takes a moment, or waits for a database: looked at again until it is gone.
  $effect(() => {
    if (!can || place.name || !trashed?.some((one) => one.erasing)) return;
    const timer = setTimeout(() => void look(), 2000);
    return () => clearTimeout(timer);
  });

  // Looked for a little after the last letter; at once when the service comes back.
  $effect(() => {
    void filter;
    void text;
    if (!can || place.name) return; // back from an account: looked for again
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
  async function lift(ip: string) {
    if (await order('ban.lift', { kind: 'ip', target: ip }, 'order.player.lifted', { name: ip })) void look();
  }
  // The name is a link, for the keyboard and a new tab.
  function open(event: MouseEvent, name: string) {
    if (!(event.target instanceof Element && event.target.closest('a')) && !getSelection()?.toString()) go(name);
  }
</script>

{#if place.name}
  <div class="accounts">{#key place.name}<AccountPage name={place.name} {map} {live} {can} />{/key}</div>
{:else}
<div class={['accounts', { stale: !live }]}>
  <div class="tools">
    <label class="search"><Icon of="search" size={19} /><input type="search" bind:value={text} placeholder={t('player.search')} aria-label={t('player.search')} maxlength="64" spellcheck="false" autocomplete="off" disabled={filter === 'ips'} /></label>
    <Pick label={t('player.show')} values={filters} name={(one) => t(`player.filter.${one}` as Key)} many={(one) => (counts[one] === undefined ? '' : count(counts[one]))} bind:value={filter} />
    {#if filter === 'trash'}<button class="red empty" disabled={!can || to_empty.accounts === 0} onclick={() => (emptying = true)}><Icon of="trash" size={17} />{t('do.empty')}</button>{/if}
  </div>
  {#if error}<div class="banner bad" role="alert"><p>{error}</p><button disabled={!can} onclick={() => void look()}>{t('do.again')}</button></div>
  {:else if !can}<div class="banner warn" role="status"><p>{t('player.no_login')}</p></div>{/if}

  <div class={{ two: filter === 'ips' }}>
    <div class="panel list">
      {#if filter === 'ips'}
        {#if ips?.length}
          <table>
            <thead><tr><th>{t('realm.address')}</th><th>{t('player.until.head')}</th><th class="far">{t('player.reason.head')}</th><th></th></tr></thead>
            <tbody>
              {#each ips as one (one.ip)}
                <tr><td class="mono"><b>{one.ip}</b></td><td>{one.expires_at === null ? t('player.for_good') : when(one.expires_at)}</td><td class="far">{one.reason}</td>
                  <td class="last"><button disabled={!can} onclick={() => lift(one.ip)}>{t('do.lift')}</button></td></tr>
              {/each}
            </tbody>
          </table>
        {:else}<p class="splash">{t(ips ? 'player.no_ip' : 'player.wait')}</p>{/if}
      {:else if trashed?.length}
        <table>
          <thead><tr><th>{t('login.name')}</th><th>{t('trash.time')}</th><th>{t('trash.characters')}</th><th class="far">{t('trash.deleted')}</th></tr></thead>
          <tbody>
            {#each trashed as one (one.id)}
              <tr onclick={(event) => open(event, one.name)}>
                <td><a class="name" href={href(one.name)}>{one.name}</a></td>
                <td title={when(one.erase_at)}>{#if one.erasing}<State tone="bad" state="trash.erasing" />{:else}{timeLeft(one)}{/if}</td>
                <td>{count(one.characters ?? undefined)}</td>
                <td class="far" title={when(one.deleted_at)}>{day(one.deleted_at)}</td>
              </tr>
            {/each}
          </tbody>
        </table>
        {#if trashed.length < total}<button class="more" disabled={!can} onclick={() => look(true)}>{t('do.more')}</button>{/if}
      {:else if rows?.length}
        <table>
          <thead><tr><th>{t('login.name')}</th><th>{t('player.state')}</th><th class="far">{t('player.role')}</th><th class="far">{t('trash.characters')}</th><th class="far">{t('player.clients')}</th><th>{t('player.seen')}</th><th class="far">{t('player.from')}</th><th class="far">{t('player.made')}</th></tr></thead>
          <tbody>
            {#each rows as one (one.id)}
              {const how = $derived(howIs(one))}
              <tr onclick={(event) => open(event, one.name)}>
                <td><a class="name" href={href(one.name)}>{one.name}</a>{#if one.totp}<span class="ok shield" title={t('player.authenticator')}><Icon of="authenticator" size={17} /></span>{/if}</td>
                <td><State tone={how.tone} state={how.state} /></td>
                <td class="far"><span class={['tag', { gm: one.gm > 0 }]}>{roleOf(one.gm)}</span></td>
                <td class="far">{count(one.characters ?? undefined)}</td>
                <td class="far">{clientsOf(one.clients)}</td>
                <td title={when(one.last_logon_at ?? 0)}>{one.last_logon_at ? ago(one.last_logon_at) : t('player.never')}</td>
                <td class="far mono">{one.last_ip ?? none}</td>
                <td class="far" title={when(one.created_at)}>{day(one.created_at)}</td>
              </tr>
            {/each}
          </tbody>
        </table>
        {#if rows.length < total}<button class="more" disabled={!can} onclick={() => look(true)}>{t('do.more')}</button>{/if}
      {:else}<p class="splash">{t(rows === null ? 'player.wait' : filter === 'trash' && !text.trim() ? 'trash.empty' : text.trim() || filter !== 'all' ? 'player.none' : 'player.empty')}</p>{/if}
    </div>

    {#if filter === 'ips'}
      <form class="panel ban" onsubmit={banAddress}>
        <h2>{t('player.ip.title')}</h2>
        <label>{t('realm.address')}<input class="mono" bind:value={ban.ip} required maxlength="64" placeholder="203.0.113.7" spellcheck="false" autocomplete="off" /></label>
        <Pick label={t('player.ban.time')} values={ban_times} name={timeName} bind:value={ban.duration} />
        <label>{t('player.reason')}<input bind:value={ban.reason} maxlength="200" autocomplete="off" /></label>
        <div class="acts"><button class="red" disabled={!can}><Icon of="ban" size={17} />{t('do.ban')}</button></div>
      </form>
    {/if}
  </div>
</div>
{/if}

{#if making}
  <AccountDialog what="new" account={null}
    onclose={(name) => {
      making = false;
      if (name) go(name.toUpperCase());
    }} />
{/if}
{#if emptying}
  <Confirm title={t('ask.empty')} action={t('do.empty')} red word={t('ask.empty.word')}
    text={t('ask.empty.text', { accounts: to_empty.accounts === 1 ? t('player.one') : t('player.many', { count: count(to_empty.accounts) }), characters: charactersOf(to_empty.characters) })}
    onanswer={async (yes) => {
      emptying = false;
      if (yes) await order('account.empty_trash', { yes: true, count: to_empty.accounts }, 'order.trash.emptied');
      if (yes) void look();
    }} />
{/if}

<style>
  .accounts { display: grid; gap: 14px; }
  .stale { filter: saturate(0.15); opacity: 0.6; }
  .two { display: grid; grid-template-columns: minmax(0, 1fr) 400px; gap: 16px; align-items: start; }
  .list { padding: 4px 0; overflow: hidden; }
  .more { display: block; margin: 12px auto; }
  a.name { color: inherit; font-weight: 700; text-decoration: none; }
  a.name:focus-visible { outline: 2px solid var(--focus); outline-offset: 3px; border-radius: 6px; }
  .empty { display: inline-flex; align-items: center; gap: 7px; margin-left: auto; }
  .shield { color: var(--tone); vertical-align: -4px; margin-left: 6px; }
  tbody tr { cursor: pointer; }
  .last { text-align: right; }
  .ban { display: grid; gap: 14px; }
  .ban h2 { margin: 0; }
  @media (max-width: 1100px) { .two { grid-template-columns: minmax(0, 1fr); } }
</style>
