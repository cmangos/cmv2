<script lang="ts">
  import { none } from '../lib/format.ts';
  import { t } from '../lib/i18n.svelte.ts';
  import type { Creature } from './game.svelte.ts';
  import Link from './Link.svelte';
  import Pic from './Pic.svelte';
  import Waiting from './Waiting.svelte';
  import { number, sexName, wornName } from './words.ts';

  let { creature }: { creature: Creature } = $props();
</script>

<article class="sheet creatures">
  <header><Pic icon={null} or={creature.race ? 'account' : 'creatures'} size={72} /><div><h2>{creature.name || none}</h2><span>{t('data.look.number', { id: creature.id })}</span></div></header>
  <div class="facts">
    {#if creature.race}<div><b>{creature.race}</b>{t('data.race')}</div><div><b>{sexName(creature.sex)}</b>{t('data.sex')}</div>{/if}
    <div><b>{number(creature.scale)}</b>{t('data.scale')}</div>
    <div><b>{creature.height > 0 ? t('data.meters', { count: number(creature.height) }) : none}</b>{t('data.height')}</div>
    <div><b>{t(creature.can_be_ridden ? 'data.yes' : 'player.no')}</b>{t('data.ridden')}</div>
  </div>
  <h3>{t('data.files')}</h3>
  <p class="mono file">{creature.file}{#each creature.skins as one, i (i)}<br />{one}{/each}</p>
  {#if creature.wears.length}
    <h3>{t('data.wears')}</h3>
    <div class="links">{#each creature.wears as one (one.place)}<span class="plain"><Pic icon={one.icon} or="items" size={30} />{wornName(one.place)}</span>{/each}</div>
  {/if}
  {#if creature.same_model.length}
    <h3>{t('data.same_model')}</h3>
    <div class="links">{#each creature.same_model as one (one.id)}<Link to="creatures" id={one.id}>{one.skin || one.id}</Link>{/each}</div>
  {/if}
  <Waiting what={['name_level', 'life', 'loot', 'spells', 'where', 'sells', 'quests']} />
</article>

<style>
  .file { margin: 0; font-size: 14.5px; overflow-wrap: anywhere; color: var(--text-2); }
  .plain { display: inline-flex; align-items: center; gap: 9px; padding: 4px 13px 4px 5px; border-radius: 10px; background: var(--surface-hover); font-weight: 600; font-size: 15px; }
</style>
