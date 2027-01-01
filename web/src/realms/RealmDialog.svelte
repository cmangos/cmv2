<script lang="ts">
  // A new realm, or another look for one that is there. Only what was changed is sent.
  import { untrack } from 'svelte';
  import { api } from '../lib/api.ts';
  import { t } from '../lib/i18n.svelte.ts';
  import { say, whyNot, type Args } from '../lib/orders.svelte.ts';
  import type { RealmInfo } from '../map/types.ts';
  import { placeOf, states, types, versions } from './model.ts';

  let { realm, onclose }: { realm: RealmInfo | null; onclose: () => void } = $props();

  // As it was when this was opened: what comes from the server meanwhile must not write over what is typed.
  const before = untrack(() => realm);
  const place = before ? placeOf(before.address) : { host: '127.0.0.1', port: 8085 };
  const start = {
    name: before?.name ?? '',
    expansion: before?.expansion ?? 2,
    type: before?.type ?? 0,
    state: before?.state ?? 'normal',
    address: place.host,
    port: place.port as number | null,
    max_players: (before?.max_players ?? 0) as number | null,
    allowed_security: before?.allowed_security ?? 0,
    motd: before?.motd ?? '',
  };
  const form = $state({ ...start });

  const longest = 1024; // bytes, as the server counts them

  let dialog = $state<HTMLDialogElement>();
  let error = $state('');
  let busy = $state(false);
  $effect(() => dialog?.showModal());

  async function save(event: SubmitEvent) {
    event.preventDefault();
    if (busy) return;
    const wanted = { ...form, name: form.name.trim(), address: form.address.trim(), motd: form.motd.trim(), max_players: form.max_players ?? 0, port: form.port ?? 8085 };
    const args: Args = {};
    for (const key of Object.keys(start) as (keyof typeof start)[]) if (!before || wanted[key] !== start[key]) args[key] = wanted[key];
    if (!before && wanted.motd === '') delete args.motd; // the server's own word of welcome
    if (before && Object.keys(args).length === 0) {
      dialog?.close();
      return;
    }
    if (new TextEncoder().encode(wanted.motd).length > longest) {
      error = t('realm.motd.long');
      return;
    }
    busy = true;
    error = '';
    try {
      if (before) await api.order('realm.set', { realm: String(before.realm), ...args });
      else await api.order('realm.create', args);
      say(t(before ? 'order.realm.changed' : 'order.realm.made', { name: wanted.name }));
      dialog?.close();
    } catch (failure) {
      error = whyNot(failure);
    } finally {
      busy = false;
    }
  }
</script>

<dialog bind:this={dialog} aria-labelledby="realm-title" {onclose}>
  <form onsubmit={save}>
    <h2 id="realm-title">{before ? t('realm.edit', { name: before.name ?? '' }) : t('realm.new')}</h2>
    <label>{t('realm.name')}<input bind:value={form.name} maxlength="32" required spellcheck="false" autocomplete="off" /></label>
    <div class="two">
      <label>{t('realm.version')}
        {#if before}<input value={versions[before.expansion ?? 2]} disabled />
        {:else}<select bind:value={form.expansion}>{#each versions as version, i (version)}<option value={i}>{version}</option>{/each}</select>{/if}
      </label>
      <label>{t('realm.type')}
        <select bind:value={form.type}>
          {#each Object.entries(types) as [value, name] (value)}<option value={Number(value)}>{t(`type.${name}`)}</option>{/each}
          {#if !(start.type in types)}<option value={start.type}>{start.type}</option>{/if}
        </select>
      </label>
    </div>
    <div class="two wide">
      <label>{t('realm.address')}<input class="mono" bind:value={form.address} required spellcheck="false" autocomplete="off" /></label>
      <label>{t('realm.port')}<input type="number" min="1" max="65535" bind:value={form.port} required /></label>
    </div>
    <p class="muted">{t('realm.address.help')}</p>
    <div class="two">
      <label>{t('realm.state')}<select bind:value={form.state}>{#each states as one (one)}<option value={one}>{t(`mark.${one}`)}</option>{/each}</select></label>
      <label>{t('realm.max')}<input type="number" min="0" max="100000" bind:value={form.max_players} /></label>
    </div>
    <label>{t('realm.who')}
      <select bind:value={form.allowed_security}>
        <option value={0}>{t('who.all')}</option>
        {#each [1, 2, 3] as level (level)}<option value={level}>{t('who.level', { level })}</option>{/each}
      </select>
    </label>
    <label>{t('realm.motd')}<textarea bind:value={form.motd} rows="3" maxlength={longest}></textarea></label>
    <p class="muted">{t(before ? 'realm.motd.help' : 'realm.motd.new')}</p>
    {#if !before}<p class="muted">{t('realm.database.help')}</p>{/if}
    {#if error}<p class="error" role="alert">{error}</p>{/if}
    <div class="actions">
      <button type="button" onclick={() => dialog?.close()}>{t('password.cancel')}</button>
      <button class="primary" type="submit" disabled={busy}>{t(before ? 'realm.save' : 'realm.make')}</button>
    </div>
  </form>
</dialog>

<style>
  dialog { width: min(560px, calc(100vw - 32px)); }
  form { display: grid; gap: 14px; }
  .two { display: grid; grid-template-columns: 1fr 1fr; gap: 14px; align-items: end; }
  .wide { grid-template-columns: minmax(0, 1fr) 120px; }
  .muted { font-size: 14px; margin-top: -6px; }
  @media (max-width: 480px) { .two { grid-template-columns: minmax(0, 1fr); } }
</style>
