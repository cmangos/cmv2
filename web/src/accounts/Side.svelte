<script lang="ts">
  // One account: what is known of it, and what can be done with it.
  import { ago, count, day, when, none } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { t } from '../lib/i18n.svelte.ts';
  import State from '../map/State.svelte';
  import type { What } from './AccountDialog.svelte';
  import { clientsOf, howIs, roleOf, timeLeft, type Account } from './model.ts';

  let { account, can, onask, onlift, onauthenticator, ondelete, onrestore, onerase }:
    { account: Account; can: boolean; onask: (what: What) => void; onlift: () => void; onauthenticator: () => void; ondelete: () => void; onrestore: () => void; onerase: () => void } = $props();
  const how = $derived(howIs(account));
</script>

<aside class="panel login" aria-label={account.name}>
  <header>
    <span class="tile"><Icon of="account" size={24} /></span>
    <div><h2>{account.name}</h2><span>{roleOf(account.gm)}</span></div>
    <State tone={how.tone} state={how.state} />
  </header>
  {#if account.erasing}<p class="note bad"><b>{t('trash.erasing')}</b>{account.still_there ? t('trash.waits', { why: account.still_there }) : t('trash.erasing.text')}</p>
  {:else if account.deleted_at}<p class="note warn"><b>{t('trash.left', { time: timeLeft(account) })}</b>{t('trash.since', { time: when(account.deleted_at) })}</p>{/if}
  {#each account.bans as ban (ban.id)}
    <p class="note bad"><b>{ban.expires_at === null ? t('player.banned.for_good') : t('player.banned.until', { time: when(ban.expires_at) })}</b>
      {ban.reason ? t('player.why', { reason: ban.reason, author: ban.author }) : t('player.by', { author: ban.author })}</p>
  {/each}
  {#if account.muted}<p class="note warn"><b>{t('player.muted.until', { time: when(account.mute_until ?? 0) })}</b></p>{/if}
  <dl>
    <dt>{t('player.seen')}</dt><dd title={when(account.last_logon?.at)}>{account.last_logon ? ago(account.last_logon.at) : t('player.never')}</dd>
    <dt>{t('player.from')}</dt><dd class="mono">{account.last_logon?.ip || none}</dd>
    <dt>{t('player.clients')}</dt><dd>{clientsOf(account.clients)}</dd>
    {#if account.locked}<dt>{t('player.only_from')}</dt><dd class="mono">{account.locked_ip || none}</dd>{/if}
    <dt>{t('player.authenticator')}</dt><dd>{t(account.totp ? 'player.yes' : 'player.no')}{#if account.totp && !account.deleted_at}<button class="small" disabled={!can} title={t('do.authenticator')} onclick={onauthenticator}>{t('do.remove')}</button>{/if}</dd>
    <dt>{t('player.wrong')}</dt><dd>{account.failed_logins}</dd>
    <dt>{t('player.email')}</dt><dd>{account.email || none}</dd>
    <dt>{t('trash.characters')}</dt><dd>{count(account.characters ?? undefined)}</dd>
    <dt>{t('player.made')}</dt><dd>{day(account.created_at)}</dd>
  </dl>
  {#if account.deleted_at}
    {#if !account.erasing}
      <div class="acts">
        <button class="primary" disabled={!can} onclick={onrestore}><Icon of="restore" size={17} />{t('do.restore')}</button>
        <button class="red" disabled={!can} onclick={onerase}><Icon of="trash" size={17} />{t('do.erase')}</button>
      </div>
    {/if}
  {:else}
    {#if account.banned}<button class="primary lift" disabled={!can} onclick={onlift}>{t('do.lift')}</button>{/if}
    <div class="keys">
      <button disabled={!can} onclick={() => onask('edit')}><Icon of="edit" size={19} />{t('do.edit')}</button>
      <button disabled={!can} onclick={() => onask('password')}><Icon of="password" size={19} />{t('login.password')}</button>
      {#if !account.banned}<button class="red" disabled={!can} onclick={() => onask('ban')}><Icon of="ban" size={19} />{t('do.ban')}</button>{/if}
      <button class="red" disabled={!can} onclick={ondelete}><Icon of="trash" size={19} />{t('do.delete')}</button>
    </div>
  {/if}
</aside>

<style>
  header { display: flex; align-items: center; gap: 12px; margin-bottom: 14px; }
  header > div { flex: 1; min-width: 0; color: var(--muted); }
  h2 { font-size: 21px; line-height: 1.2; margin: 0; color: var(--text); overflow-wrap: anywhere; }
  .note { margin: 0 0 12px; padding: 11px 14px; border-left: 4px solid var(--tone); border-radius: 10px; background: var(--surface-dim); font-size: 15px; color: var(--text-2); overflow-wrap: anywhere; }
  .note b { display: block; color: var(--text); }
  dl { display: grid; grid-template-columns: auto minmax(0, 1fr); gap: 7px 14px; margin: 0 0 18px; }
  dt { color: var(--muted); }
  dd { margin: 0; text-align: right; font-weight: 600; overflow-wrap: anywhere; }
  dd.mono { font-size: 14.5px; }
  /* What can be done, on one line whatever the language: the picture above its word, all of one width. */
  .keys { display: grid; grid-auto-flow: column; grid-auto-columns: minmax(0, 1fr); gap: 8px; }
  .keys button { display: grid; justify-items: center; align-content: center; gap: 5px; padding: 10px 2px 8px; font-size: 13px; font-weight: 600; line-height: 1.2; text-align: center; }
  .lift { width: 100%; margin-bottom: 10px; }
  .small { margin-left: 10px; padding: 1px 9px; font-size: 13.5px; font-weight: 600; }
</style>
