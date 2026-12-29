<script lang="ts">
  // One account: its characters on every realm, when and from where it came, what it was forbidden, and what can be done with it.
  import { api, Refused } from '../lib/api.ts';
  import Confirm from '../lib/Confirm.svelte';
  import { ago, count, day, duration, none, when } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { t } from '../lib/i18n.svelte.ts';
  import { order, whyNot, type Args } from '../lib/orders.svelte.ts';
  import State from '../map/State.svelte';
  import type { ServerMap } from '../map/types.ts';
  import AccountDialog, { type What } from './AccountDialog.svelte';
  import { Characters } from './characters.svelte.ts';
  import { charactersOf, clientsOf, howIs, roleOf, timeLeft, type Account, type Ban, type History } from './model.ts';
  import OnRealm from './OnRealm.svelte';
  import { href, place, views } from './place.svelte.ts';

  // Another account is another page: made anew ({#key}).
  let { name, map, live, can }: { name: string; map: ServerMap; live: boolean; can: boolean } = $props();
  let account = $state<Account | null>(null);
  let history = $state<History | null>(null);
  let missing = $state(false);
  let error = $state('');
  let what = $state<What | null>(null);
  let asked = $state<'delete' | 'erase' | 'authenticator' | null>(null);
  const characters = new Characters();
  const realms = $derived(map.realms ?? []);

  async function look() {
    try {
      const [shown, past] = await Promise.all([api.order<Account>('account.show', { name }), api.order<History>('account.history', { name })]);
      [account, history, missing, error] = [shown, past, false, ''];
      await characters.look(shown.id, realms.map((one) => one.realm));
    } catch (failure) {
      if (failure instanceof Refused && failure.code === 'not_found') missing = true;
      else error = whyNot(failure);
    }
  }
  // At first, when login comes back, and when there is one more realm.
  const numbers = $derived(realms.map((one) => one.realm).join());
  $effect(() => {
    void numbers;
    if (can) void look();
  });
  // One that leaves takes a moment, or waits for a database: looked at again until it is gone.
  $effect(() => {
    if (!can || !account?.erasing) return;
    void history; // each time
    const timer = setTimeout(() => void look(), 2000);
    return () => clearTimeout(timer);
  });

  async function change(order_name: string, args: Args, done: Parameters<typeof order>[2]) {
    await order(order_name, { name, ...args }, done, { name });
    void look();
  }
  async function lift() {
    await order('ban.lift', { kind: 'account', target: name }, 'order.player.lifted', { name });
    void look();
  }

  const how = $derived(account ? howIs(account) : null);
  const playing = $derived(characters.alive.find((one) => one.in_world));
  const played = $derived(characters.alive.reduce((all, one) => all + one.played, 0));
  const shown = $derived(realms.filter((one) => characters.on[one.realm]?.characters.length || characters.on[one.realm]?.error));
  const icons = { characters: 'account', logons: 'data', bans: 'supervisor' };
  const many = $derived({ characters: characters.known ? characters.alive.length : undefined, logons: history?.logons_total, bans: history?.bans_total });
  const endOf = (ban: Ban) =>
    ban.lifted_at ? t('ban.lifted', { time: when(ban.lifted_at), author: ban.lifted_by || none }) : ban.expires_at === null ? t('player.for_good') : t(ban.active ? 'ban.until' : 'ban.over', { time: when(ban.expires_at) });
</script>

<a class="back" href="#accounts"><Icon of="back" size={18} />{t('nav.accounts')}</a>
{#if missing}<p class="panel splash">{t('player.gone', { name })}</p>
{:else if !account || !how}<p class="panel splash">{error || t(can ? 'player.wait' : 'player.no_login')}</p>
{:else}
  <header class="login">
    <span class="tile"><Icon of="account" size={28} /></span>
    <div class="who">
      <h2>{account.name} {#if playing && !account.banned}<State tone="ok" state="char.playing" />{:else}<State tone={how.tone} state={how.state} />{/if}</h2>
      <p>{roleOf(account.gm)} · {t('player.made')} {day(account.created_at)}</p>
    </div>
    <div class="acts">
      {#if !account.deleted_at}
        <button disabled={!can} onclick={() => (what = 'edit')}><Icon of="edit" size={17} />{t('do.edit')}</button>
        <button disabled={!can} onclick={() => (what = 'password')}><Icon of="password" size={17} />{t('login.password')}</button>
        {#if !account.banned}<button class="red" disabled={!can} onclick={() => (what = 'ban')}><Icon of="ban" size={17} />{t('do.ban')}</button>{/if}
        <button class="red" disabled={!can} onclick={() => (asked = 'delete')}><Icon of="trash" size={17} />{t('do.delete')}</button>
      {:else if !account.erasing}<button class="red" disabled={!can} onclick={() => (asked = 'erase')}><Icon of="trash" size={17} />{t('do.erase')}</button>{/if}
    </div>
  </header>

  {#if error}<div class="banner bad" role="alert"><p>{error}</p><button disabled={!can} onclick={() => void look()}>{t('do.again')}</button></div>{/if}
  {#if account.erasing}<div class="banner bad"><p><b>{t('trash.erasing')}</b><br />{account.still_there ? t('trash.waits', { why: account.still_there }) : t('trash.erasing.text')}</p></div>
  {:else if account.deleted_at}<div class="banner warn"><Icon of="trash" /><p><b>{t('trash.left', { time: timeLeft(account) })}</b><br />{t('trash.since', { time: when(account.deleted_at) })}</p>
      <button class="primary" disabled={!can} onclick={() => change('account.restore', {}, 'order.player.restored')}>{t('do.restore')}</button></div>{/if}
  {#each account.bans as ban, i (ban.id)}
    <div class="banner bad"><Icon of="ban" /><p><b>{ban.expires_at === null ? t('player.banned.for_good') : t('player.banned.until', { time: when(ban.expires_at) })}</b><br />
        {ban.reason ? t('player.why', { reason: ban.reason, author: ban.author }) : t('player.by', { author: ban.author })}</p>
      {#if i === 0 && !account.deleted_at}<button disabled={!can} onclick={lift}>{t('do.lift')}</button>{/if}</div>
  {/each}
  {#if account.muted}<div class="banner warn"><p><b>{t('player.muted.until', { time: when(account.mute_until ?? 0) })}</b></p></div>{/if}

  <div class={['numbers', { stale: !live }]}>
    <div class="number store"><span class="tile"><Icon of="accounts" size={24} /></span><div><b>{count(many.characters)}</b>{characters.realms > 1 ? t('player.on_realms', { count: count(characters.realms) }) : t('trash.characters')}</div></div>
    <div class="number login"><span class="tile"><Icon of="arrivals" size={24} /></span><div><b>{characters.known ? duration(played) : none}</b>{t('player.played')}</div></div>
    <div class="number supervisor"><span class="tile"><Icon of="start" size={24} /></span><div><b>{playing?.name ?? none}</b>{t(playing ? 'player.in_game' : 'player.not_in_game')}</div></div>
  </div>

  <div class={['two', { stale: !live }]}>
    <div class="main">
      <nav class="views" aria-label={account.name}>
        {#each views as one (one)}
          <a href={href(account.name, one)} aria-current={place.view === one ? 'page' : undefined}><Icon of={icons[one]} size={19} />{t(`player.view.${one}`)}{#if many[one] !== undefined}<em>{count(many[one])}</em>{/if}</a>
        {/each}
      </nav>
      {#if place.view === 'characters'}
        {#each shown as realm (realm.realm)}<OnRealm {realm} of={characters.on[realm.realm]!} {live} can={live && !account.deleted_at} onchange={() => void look()} />
        {:else}<p class="panel splash">{t(characters.known ? 'player.no_character' : 'char.wait')}</p>{/each}
      {:else if place.view === 'logons'}
        <div class="panel list">
          {#if history?.logons.length}
            <table>
              <thead><tr><th>{t('logon.when')}</th><th>{t('realm.address')}</th><th>{t('logon.client')}</th></tr></thead>
              <tbody>{#each history.logons as one, i (i)}<tr><td>{when(one.at)}</td><td class="mono">{one.ip}</td><td>{one.client ? clientsOf([one.client]) : none}</td></tr>{/each}</tbody>
            </table>
            {#if history.logons_total > history.logons.length}<p class="muted last">{t('player.last_ones', { count: count(history.logons.length), total: count(history.logons_total) })}</p>{/if}
          {:else}<p class="splash">{t('logon.none')}</p>{/if}
        </div>
      {:else}
        <div class="panel list">
          {#if history?.bans.length}
            <table>
              <thead><tr><th>{t('logon.when')}</th><th>{t('player.reason.head')}</th><th class="far">{t('ban.by')}</th><th>{t('ban.end')}</th></tr></thead>
              <tbody>{#each history.bans as one (one.id)}<tr><td>{when(one.created_at)}</td><td>{one.reason || none}</td><td class="far">{one.author || none}</td><td class={{ active: one.active }}>{endOf(one)}</td></tr>{/each}</tbody>
            </table>
          {:else}<p class="splash">{t('ban.none')}</p>{/if}
        </div>
      {/if}
    </div>

    <aside>
      <div class="panel">
        <h2>{t('player.about')}</h2>
        <dl>
          <dt>{t('player.seen')}</dt><dd title={when(account.last_logon?.at)}>{account.last_logon ? ago(account.last_logon.at) : t('player.never')}</dd>
          <dt>{t('player.from')}</dt><dd class="mono">{account.last_logon?.ip || none}</dd>
          <dt>{t('player.clients')}</dt><dd>{clientsOf(account.clients)}</dd>
          {#if account.locked}<dt>{t('player.only_from')}</dt><dd class="mono">{account.locked_ip || none}</dd>{/if}
          <dt>{t('player.authenticator')}</dt><dd>{t(account.totp ? 'player.yes' : 'player.no')}{#if account.totp && !account.deleted_at}<button class="small" disabled={!can} title={t('do.authenticator')} onclick={() => (asked = 'authenticator')}>{t('do.remove')}</button>{/if}</dd>
          <dt>{t('player.wrong')}</dt><dd>{account.failed_logins}</dd>
          <dt>{t('player.email')}</dt><dd>{account.email || none}</dd>
        </dl>
      </div>
      <div class="panel">
        <h2>{t('player.others')}</h2>
        {#each history?.others ?? [] as one (one.id)}
          <a class="other" href={href(one.name)}><span><b>{one.name}</b><small class="mono">{one.ip}</small></span>
            {#if one.deleted}<State tone="warn" state="trash.in" />{:else if one.banned}<State tone="bad" state="player.banned" />{:else}<small title={when(one.at)}>{ago(one.at)}</small>{/if}</a>
        {:else}<p class="muted">{t('player.no_other')}</p>{/each}
      </div>
    </aside>
  </div>

  {#if what}
    <AccountDialog {what} {account} onclose={(changed) => {
      what = null;
      if (changed) void look();
    }} />
  {/if}
  {#if asked === 'delete'}
    <Confirm title={t('ask.delete', { name })} text={t('ask.delete.text', { days: String(account.trash_days ?? 30) })} action={t('do.delete')} red
      onanswer={(yes) => {
        asked = null;
        if (yes) void change('account.delete', {}, 'order.player.deleted');
      }} />
  {:else if asked === 'erase'}
    <Confirm title={t('ask.erase', { name })} text={t('ask.erase.text', { characters: charactersOf(account.characters) })} action={t('do.erase')} red word={name}
      onanswer={(yes) => {
        asked = null;
        if (yes) void change('account.erase', { yes: true }, 'order.player.erasing');
      }} />
  {:else if asked === 'authenticator'}
    <Confirm title={t('ask.authenticator', { name })} text={t('ask.authenticator.text')} action={t('do.authenticator')} red
      onanswer={(yes) => {
        asked = null;
        if (yes) void change('account.totp', { enable: false }, 'order.player.authenticator');
      }} />
  {/if}
{/if}

<svelte:window onfocus={() => can && void look()} />

<style>
  .back { justify-self: start; display: inline-flex; align-items: center; gap: 8px; color: var(--muted); font-weight: 600; text-decoration: none; }
  .back:hover { color: var(--text); }
  :is(.back, .views a, .other):focus-visible { outline: 2px solid var(--focus); outline-offset: 2px; border-radius: 8px; }
  header { display: flex; flex-wrap: wrap; align-items: center; gap: 14px 16px; }
  header .tile { width: 54px; height: 54px; }
  .who { flex: 1 1 260px; min-width: 0; }
  .who h2 { display: flex; flex-wrap: wrap; align-items: center; gap: 4px 14px; margin: 0; font-size: 26px; line-height: 1.2; overflow-wrap: anywhere; }
  .who p { margin: 2px 0 0; color: var(--text-2); }
  .stale { filter: saturate(0.15); opacity: 0.6; }
  .numbers { display: grid; grid-template-columns: repeat(auto-fit, minmax(min(220px, 100%), 1fr)); gap: 14px; }
  .number { display: flex; align-items: center; gap: 14px; min-width: 0; padding: 13px 18px; border-radius: 14px; background: var(--surface); color: var(--muted); font-size: 15px; }
  .number b { display: block; font-size: 26px; line-height: 1.15; color: var(--text); overflow-wrap: anywhere; }
  .two { display: grid; grid-template-columns: minmax(0, 1fr) 370px; gap: 16px; align-items: start; }
  .main, aside { display: grid; gap: 16px; min-width: 0; }
  .views { display: flex; flex-wrap: wrap; gap: 6px; border-bottom: 1px solid var(--line); }
  .views a { display: flex; align-items: center; gap: 9px; padding: 10px 16px; border-bottom: 3px solid transparent; color: var(--muted); font-weight: 650; text-decoration: none; }
  .views a[aria-current] { color: var(--text); border-color: var(--accent); }
  .views em { font-style: normal; font-size: 13px; background: var(--surface-hover); border-radius: 20px; padding: 1px 9px; }
  .list { padding: 4px 0; overflow: hidden; }
  .last { margin: 10px 14px; font-size: 14.5px; }
  .active { color: var(--bad); font-weight: 600; }
  dl { display: grid; grid-template-columns: auto minmax(0, 1fr); gap: 7px 14px; margin: 0; }
  dt { color: var(--muted); }
  dd { margin: 0; text-align: right; font-weight: 600; overflow-wrap: anywhere; }
  dd.mono { font-size: 14.5px; }
  .small { margin-left: 10px; padding: 1px 9px; font-size: 13.5px; font-weight: 600; }
  .other { display: flex; align-items: center; justify-content: space-between; gap: 12px; padding: 9px 0; border-top: 1px solid var(--line); color: inherit; text-decoration: none; }
  h2 + .other { border-top: 0; padding-top: 0; }
  .other:hover b { text-decoration: underline; }
  .other :is(b, small) { display: block; overflow-wrap: anywhere; }
  .other small { color: var(--muted); font-size: 14px; }
  aside p { margin: 0; }
  @media (max-width: 1100px) { .two { grid-template-columns: minmax(0, 1fr); } }
  @media (max-width: 800px) { .numbers { grid-template-columns: 1fr 1fr; gap: 10px; } .number { padding: 10px 12px; font-size: 14px; } .number b { font-size: 20px; } .number .tile { display: none; } }
</style>
