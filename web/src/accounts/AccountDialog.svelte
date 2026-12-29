<script lang="ts">
  // A new account, or one that changes: what it is, its password, a ban. Only what was changed is sent.
  import { untrack } from 'svelte';
  import { api } from '../lib/api.ts';
  import { when } from '../lib/format.ts';
  import { t } from '../lib/i18n.svelte.ts';
  import { say, whyNot, type Args } from '../lib/orders.svelte.ts';
  import Pick from '../lib/Pick.svelte';
  import { ban_times, clients, mute_times, roleOf, timeName, type Account } from './model.ts';

  export type What = 'new' | 'edit' | 'password' | 'ban';
  let { what, account, onclose }: { what: What; account: Account | null; onclose: (changed: string | null) => void } = $props();

  // As it was when this was opened.
  const before = untrack(() => account);
  const limited = before !== null && !before.clients.includes('any');
  const muted = before?.muted ? 'keep' : 'off';
  const start = { gm: before?.gm ?? 0, email: before?.email ?? '', locked: before?.locked ?? false, clients: limited ? before.clients.join(',') : 'any' };
  const form = $state({ name: '', password: '', gm: start.gm, email: start.email, locked: start.locked, mute: muted as string, duration: '3d' as string, reason: '' });
  const allowed = $state(Object.fromEntries(clients.map(([key]) => [key, !limited || before.clients.includes(key)])));
  const wanted_clients = $derived(clients.every(([key]) => allowed[key]) ? 'any' : clients.filter(([key]) => allowed[key]).map(([key]) => key).join(','));

  let dialog = $state<HTMLDialogElement>();
  let error = $state('');
  let busy = $state(false);
  let done: string | null = null;
  $effect(() => dialog?.showModal());
  const title = $derived(what === 'new' ? t('player.new') : t(`player.${what}.title`, { name: before?.name ?? '' }));

  function asked(): [string, Args, 'made' | 'changed' | 'password' | 'banned'] {
    if (what === 'new') {
      const args: Args = { name: form.name.trim(), password: form.password, gm: form.gm, clients: wanted_clients };
      if (form.email.trim()) args.email = form.email.trim();
      return ['account.create', args, 'made'];
    }
    const name = before!.name;
    if (what === 'password') return ['account.password', { name, password: form.password }, 'password'];
    if (what === 'ban') return ['ban.account', { name, duration: form.duration, ...(form.reason.trim() ? { reason: form.reason.trim() } : {}) }, 'banned'];
    const args: Args = { name };
    if (form.gm !== start.gm) args.gm = form.gm;
    if (form.email.trim() !== start.email) args.email = form.email.trim();
    if (form.locked !== start.locked) args.locked = form.locked;
    if (wanted_clients !== start.clients) args.clients = wanted_clients;
    if (form.mute !== muted) args.mute = form.mute;
    return ['account.set', args, 'changed'];
  }

  async function save(event: SubmitEvent) {
    event.preventDefault();
    if (busy) return;
    if (wanted_clients === '') {
      error = t('player.clients.none');
      return;
    }
    const [name, args, said] = asked();
    if (name === 'account.set' && Object.keys(args).length === 1) return dialog?.close();
    busy = true;
    error = '';
    try {
      await api.order(name, args);
      done = String(args.name).toUpperCase();
      say(t(`order.player.${said}`, { name: done }));
      dialog?.close();
    } catch (failure) {
      error = whyNot(failure);
    } finally {
      busy = false;
    }
  }
</script>

<dialog bind:this={dialog} aria-labelledby="account-title" onclose={() => onclose(done)}>
  <form onsubmit={save}>
    <h2 id="account-title">{title}</h2>
    {#if what === 'new'}
      <label>{t('player.name')}<input bind:value={form.name} maxlength="16" required spellcheck="false" autocomplete="off" autocapitalize="characters" /></label>
    {/if}
    {#if what === 'new' || what === 'password'}
      <label>{t('login.password')}<input type="password" bind:value={form.password} maxlength="16" required autocomplete="new-password" /></label>
      <p class="muted">{t('player.password.rule')}</p>
    {/if}
    {#if what === 'ban'}
      <Pick label={t('player.ban.time')} values={ban_times} name={timeName} bind:value={form.duration} />
      <label>{t('player.reason')}<input bind:value={form.reason} maxlength="200" autocomplete="off" /></label>
      <p class="muted">{t('player.ban.note')}</p>
    {/if}
    {#if what === 'new' || what === 'edit'}
      <div class="part"><b>{t('player.role')}</b><Pick label={t('player.role')} values={[0, 1, 2, 3]} name={roleOf} bind:value={form.gm} /></div>
      <div class="part"><b>{t('player.clients')}</b>
        <div class="checks">{#each clients as [key, version] (key)}<label class="check"><input type="checkbox" bind:checked={allowed[key]} />{version}</label>{/each}</div>
      </div>
      {#if what === 'edit'}
        <div class="part"><b>{t('player.mute')}</b>
          <Pick label={t('player.mute')} values={before?.muted ? ['keep', ...mute_times] : mute_times}
            name={(one) => (one === 'keep' ? t('player.until', { time: when(before?.mute_until ?? 0) }) : timeName(one))} bind:value={form.mute} />
        </div>
        <label class="check"><input type="checkbox" bind:checked={form.locked} />{t('player.lock')}</label>
      {/if}
      <label>{t('player.email')}<input type="email" bind:value={form.email} maxlength="254" autocomplete="off" /></label>
    {/if}
    {#if error}<p class="error" role="alert">{error}</p>{/if}
    <div class="actions">
      <button type="button" onclick={() => dialog?.close()}>{t('password.cancel')}</button>
      <button class={what === 'ban' ? 'danger' : 'primary'} type="submit" disabled={busy}>{t(what === 'new' ? 'realm.make' : what === 'ban' ? 'do.ban' : 'realm.save')}</button>
    </div>
  </form>
</dialog>

<style>
  dialog { width: min(520px, calc(100vw - 32px)); }
  form { display: grid; gap: 16px; }
  .part { display: grid; gap: 8px; }
  .part b { font-weight: 550; }
  .muted { font-size: 14px; margin-top: -8px; }
  .checks { display: flex; flex-wrap: wrap; gap: 8px 20px; }
</style>
