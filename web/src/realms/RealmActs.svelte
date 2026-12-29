<script lang="ts">
  // What can be done with a realm: the same from its box and from its page.
  import Confirm from '../lib/Confirm.svelte';
  import Icon from '../lib/Icon.svelte';
  import { t } from '../lib/i18n.svelte.ts';
  import { order, type Args } from '../lib/orders.svelte.ts';
  import type { RealmInfo } from '../map/types.ts';
  import RealmDialog from './RealmDialog.svelte';

  // `can`: login answers; without it, nothing can be changed.
  let { realm, can }: { realm: RealmInfo; can: boolean } = $props();
  let editing = $state(false);
  let closing = $state(false);
  let busy = $state(false);
  const wait = $derived(!can || busy);

  async function set(args: Args, done: 'opened' | 'closed' | 'locked' | 'unlocked') {
    busy = true;
    await order('realm.set', { realm: String(realm.realm), ...args }, `order.realm.${done}`, { name: realm.name ?? '' });
    busy = false;
  }
</script>

<div class="acts">
  <button disabled={wait} onclick={() => (editing = true)}><Icon of="edit" size={17} />{t('do.edit')}</button>
  {#if realm.open}
    {#if realm.state === 'locked'}<button disabled={wait} onclick={() => set({ state: 'normal' }, 'unlocked')}><Icon of="unlock" size={17} />{t('do.unlock')}</button>
    {:else}<button disabled={wait} onclick={() => set({ state: 'locked' }, 'locked')}><Icon of="lock" size={17} />{t('do.lock')}</button>{/if}
    <button class="red" disabled={wait} onclick={() => (closing = true)}><Icon of="stop" size={17} />{t('do.close')}</button>
  {:else}
    <button class="primary" disabled={wait} onclick={() => set({ online: true }, 'opened')}><Icon of="start" size={17} />{t('do.open')}</button>
  {/if}
</div>

{#if editing}<RealmDialog {realm} onclose={() => (editing = false)} />{/if}
{#if closing}
  <Confirm title={t('ask.close', { name: realm.name ?? '' })} text={t('ask.close.text')} action={t('do.close')} red
    onanswer={(yes) => {
      closing = false;
      if (yes) void set({ online: false }, 'closed');
    }} />
{/if}

<style>
  .acts button { padding: 8px 10px; gap: 7px; font-size: 15px; }
</style>
