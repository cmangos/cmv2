<script lang="ts">
  import { count } from '../lib/format.ts';
  import { t } from '../lib/i18n.svelte.ts';
  import type { Faction } from './game.svelte.ts';
  import Link from './Link.svelte';
  import Pic from './Pic.svelte';
  import Waiting from './Waiting.svelte';
  import { nameOf, standingOf } from './words.ts';

  let { faction }: { faction: Faction } = $props();
</script>

<article class="sheet factions">
  <header><Pic icon={null} or="factions" size={72} /><div><h2>{nameOf('factions', faction)}</h2><span>{[faction.parent?.name, t('data.faction', { id: faction.id })].filter(Boolean).join(' · ')}</span></div></header>
  {#if faction.text}<p class="quote">{faction.text}</p>{/if}
  {#if faction.starts.length}
    <h3>{t('data.starts')}</h3>
    <div class="facts wide">{#each faction.starts as one, i (i)}<div><b>{standingOf(one.base)} <small>{count(one.base)}</small></b>{[one.races.join(', '), one.classes.join(', ')].filter(Boolean).join(' · ')}</div>{/each}</div>
  {:else}<p class="muted">{t(faction.reputation ? 'data.starts.none' : 'data.no_reputation')}</p>{/if}
  {#each ['enemies', 'friends'] as const as key (key)}
    {#if faction[key].length}<h3>{t(`data.${key}`)}</h3><div class="links">{#each faction[key] as one (one.id)}<Link to="factions" id={one.id}>{nameOf('factions', one)}</Link>{/each}</div>{/if}
  {/each}
  {#if faction.parent}<h3>{t('data.in')}</h3><div class="links"><Link to="factions" id={faction.parent.id}>{faction.parent.name}</Link></div>{/if}
  <Waiting what={['members', 'rewards']} />
</article>

<style>
  .wide { grid-template-columns: repeat(auto-fill, minmax(230px, 1fr)); }
  small { font-size: 14px; font-weight: 500; color: var(--muted); }
</style>
