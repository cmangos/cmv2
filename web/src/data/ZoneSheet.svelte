<script lang="ts">
  import Icon from '../lib/Icon.svelte';
  import { t, type Key } from '../lib/i18n.svelte.ts';
  import { files, place, type Zone } from './game.svelte.ts';
  import Link from './Link.svelte';
  import Pic from './Pic.svelte';
  import Waiting from './Waiting.svelte';

  let { zone }: { zone: Zone } = $props();
  let chosen = $state(0);
  let hidden = $state<Record<string, boolean>>({});
  let broken = $state('');
  const map = $derived(zone.maps[chosen] ?? zone.maps[0]);
  const from = $derived(map ? `/game/${place.version}/worldmap/${map.image}.png` : '');
  const sorts = $derived((['flight', 'graveyard'] as const).map((kind) => ({ kind, count: map?.pins.filter((one) => one.kind === kind).length ?? 0 })).filter((one) => one.count));
  const no_maps = $derived(files.versions?.find((one) => one.version === place.version)?.no_maps);
</script>

<article class="sheet zones">
  <header><Pic icon={null} or={zone.type ? 'realms' : 'zones'} size={72} /><div><h2>{zone.name}</h2><span>{[zone.map, zone.type ? t(`map.${zone.type}` as Key) : '', t('data.zone', { id: zone.id })].filter(Boolean).join(' · ')}</span></div></header>
  {#if map && broken !== from}
    <div class="paint">
      <img src={from} alt={t('data.map.of', { name: zone.name })} width={map.width} height={map.height} onerror={() => (broken = from)} />
      {#each map.pins as pin, i (i)}{#if !hidden[pin.kind]}<span class="pin {pin.kind}" style:left="{pin.x}%" style:top="{pin.y}%" title={pin.name} role="img" aria-label={pin.name}><Icon of={pin.kind} size={14} /></span>{/if}{/each}
    </div>
    {#if zone.maps.length > 1 || sorts.length}
      <div class="chips">
        {#if zone.maps.length > 1}{#each zone.maps as one, i (one.image)}<button class="chip" aria-pressed={map === one} onclick={() => (chosen = i)}>{one.floor ? t('data.floor', { count: one.floor }) : t('data.surface')}</button>{/each}{/if}
        {#each sorts as one (one.kind)}<button class="chip {one.kind}" aria-pressed={!hidden[one.kind]} onclick={() => (hidden[one.kind] = !hidden[one.kind])}><span class="mark"><Icon of={one.kind} size={16} /></span>{t(`data.${one.kind}`)} <em>{one.count}</em></button>{/each}
      </div>
    {/if}
  {:else}<p class="muted">{no_maps ? t('data.no_maps') : t('data.no_map')}</p>{/if}
  <div class="facts">
    {#if zone.level > 0}<div><b>{zone.level}</b>{t('data.zone.level')}</div>{/if}
    {#if zone.players > 0}<div><b>{zone.players}</b>{t('data.players')}</div>{/if}
    <div><b>{zone.map_id}</b>{t('data.map.number')}</div>
  </div>
  {#if zone.parent}<h3>{t('data.in')}</h3><div class="links"><Link to="zones" id={zone.parent.id}>{zone.parent.name}</Link></div>{/if}
  {#if zone.places.length}<h3>{t('data.places.title')}</h3><div class="links">{#each zone.places as one (one.id)}<Link to="zones" id={one.id}>{one.name}</Link>{/each}</div>{/if}
  <Waiting what={['creatures', 'gather', 'quests']} />
</article>

<style>
  .paint { position: relative; max-width: 1002px; border: 1px solid var(--line); border-radius: 14px; overflow: hidden; }
  .paint img { display: block; width: 100%; height: auto; }
  .pin { position: absolute; transform: translate(-50%, -50%); width: 26px; height: 26px; border-radius: 50%; display: grid; place-items: center; color: #17171b; background: var(--pin); border: 2px solid #17171b; }
  .flight { --pin: #ffc24d; }
  .graveyard { --pin: #e6e1ee; }
  .mark { display: inline-flex; padding: 3px; border-radius: 50%; color: #17171b; background: var(--pin); }
  .chips { margin: 12px 0 14px; }
  .chips em { font-style: normal; color: var(--muted); }
  .paint + .facts { margin-top: 14px; }
</style>
