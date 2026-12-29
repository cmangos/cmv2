<script lang="ts">
  import { none } from '../lib/format.ts';
  import { t } from '../lib/i18n.svelte.ts';
  import type { Item } from './game.svelte.ts';
  import Link from './Link.svelte';
  import Pic from './Pic.svelte';
  import Waiting from './Waiting.svelte';
  import { nameOf, slotName } from './words.ts';

  let { item }: { item: Item } = $props();
</script>

<article class="sheet items">
  <header><Pic icon={item.icon} or="items" size={72} /><div><h2>{nameOf('items', item)}</h2><span>{[item.class_name, item.sort].filter(Boolean).join(' · ')}</span></div></header>
  <div class="facts">
    <div><b>{item.class_name || none}</b>{t('data.family')}</div>
    <div><b>{item.sort || none}</b>{t('data.sort')}</div>
    <div><b>{slotName(item.slot) || none}</b>{t('data.slot')}</div>
    <div><b>{item.look || none}</b>{t('data.look')}</div>
  </div>
  {#if item.made_by.length}
    <h3>{t('data.made_by')}</h3>
    <div class="links">{#each item.made_by as one (one.id)}<Link to="spells" id={one.id} icon={one.icon}>{nameOf('spells', one)}</Link>{/each}</div>
  {/if}
  {#if item.used_by.length}
    <h3>{t('data.used_by')}</h3>
    <div class="links">{#each item.used_by as one (one.id)}<Link to="spells" id={one.id} icon={one.icon}>{nameOf('spells', one)}</Link>{/each}</div>
  {/if}
  {#each item.sets as set (set.id)}
    <h3>{t('data.set', { name: set.name })}</h3>
    <div class="links">{#each set.items as one, i (i)}<Link to="items" id={one.id} icon={one.icon} on={one.id === item.id}>{one.id}</Link>{/each}</div>
    {#if set.bonuses.length}<div class="links bonus">{#each set.bonuses as one, i (i)}<Link to="spells" id={one.id} icon={one.icon}>{t('data.pieces', { count: one.pieces, name: one.name })}</Link>{/each}</div>{/if}
  {/each}
  <Waiting what={['name', 'damage', 'stats', 'price', 'dropped', 'sold']} />
</article>

<style>
  .bonus { margin-top: 8px; }
</style>
