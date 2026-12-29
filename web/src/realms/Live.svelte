<script lang="ts">
  // The painted maps of the client, and those who play where they are.
  import Missing from '../data/Missing.svelte';
  import { versions } from '../data/game.svelte.ts';
  import Confirm from '../lib/Confirm.svelte';
  import { count, duration } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { t } from '../lib/i18n.svelte.ts';
  import { order } from '../lib/orders.svelte.ts';
  import type { Names } from './atlas.svelte.ts';
  import Badge from './Badge.svelte';
  import { alliance, type People } from './people.svelte.ts';
  import { go, href, place } from './place.svelte.ts';
  import type { Player, Zone } from './types.ts';
  import { gather, landsOf, placeInZone, placeOf, shapeOf, zoneAt, type At } from './where.ts';

  let { people, names, realm, live }: { people: People; names: Names; realm: number; live: boolean } = $props();

  const rows_shown = 60; // of a list beside the map
  const number = $derived(versions.find(([key]) => key === names.version)![1]);
  const atlas = $derived(names.atlas?.continents.length ? names.atlas : null);
  const players = $derived(people.players ?? []);
  const placed = $derived(atlas ? players.map((player) => ({ player, on: placeOf(atlas, player) })) : []);
  const elsewhere = $derived(atlas ? placed.filter((one) => !one.on).map((one) => one.player) : []);
  const on = (map: number) => placed.filter((one) => one.on?.continent.map === map);

  // --- What is shown: what the address says, else where the player that is followed is, else where the most of them are ---
  const chosen = $derived(place.player === null ? undefined : players.find((one) => one.id === place.player));
  const zones = $derived(atlas?.continents.flatMap((continent) => continent.zones.map((zone) => ({ zone, continent }))) ?? []);
  const followed = $derived(place.continent === null && place.zone === null && chosen ? (zones.find(({ zone }) => zone.area === chosen.zone && zone.images.some((image) => placeInZone(zone, image, chosen))) ?? null) : null);
  let first = $state<number | null>(null); // found once: the map does not change by itself under the eyes
  $effect(() => {
    if (first === null && atlas && people.players)
      first = atlas.continents.map((one) => ({ map: one.map, count: on(one.map).length })).reduce((a, b) => (b.count > a.count ? b : a)).map;
  });
  const here = $derived(zones.find(({ zone }) => zone.area === place.zone) ?? followed);
  const continent = $derived(
    here?.continent ?? atlas?.continents.find((one) => one.map === place.continent) ??
      (chosen && place.continent === null ? placed.find((one) => one.player === chosen)?.on?.continent : undefined) ??
      atlas?.continents.find((one) => one.map === first) ?? atlas?.continents[0],
  );
  const zone = $derived(here?.zone ?? null);
  let floor = $state(0);
  const picture = $derived(zone ? (zone.images.find((one) => one.floor === floor) ?? zone.images[0]!) : continent?.images[0]);
  const lands = $derived(atlas && continent ? landsOf(atlas, continent) : null);

  // --- The dots ---
  let width = $state(900);
  let height = $state(600);
  const seen = $derived.by((): { player: Player; at: At }[] => {
    if (!continent || !picture) return [];
    if (!zone) return on(continent.map).map(({ player, on: its }) => ({ player, at: its!.at }));
    return players.flatMap((player) => { const at = placeInZone(zone, picture, player); return at ? [{ player, at }] : []; });
  });
  const dots = $derived(gather(seen.filter((one) => one.player.id !== place.player), width, height));
  const mine = $derived(seen.find((one) => one.player.id === place.player));
  const side = (one: Player) => (alliance.includes(one.race) ? 'alliance' : 'horde');
  const sideOf = (all: Player[]) => (all.every((one) => side(one) === side(all[0]!)) ? side(all[0]!) : 'both');
  const target = (player: number | null) => href({ realm, zone: place.zone ?? zone?.area ?? null, continent: zone ? null : (continent?.map ?? null), player });

  // --- The zone under the pointer ---
  let pointed = $state.raw<Zone | null>(null); // the very one of the atlas
  const lit = $derived(!zone && pointed && lands && continent ? shapeOf(lands, continent, pointed) : null);
  const inZone = $derived.by(() => {
    const out = new Map<number, number>();
    for (const one of players) out.set(one.zone, (out.get(one.zone) ?? 0) + 1);
    return out;
  });
  const howMany = (area: number) => { const n = inZone.get(area) ?? 0; return n === 0 ? t('world.nobody') : n === 1 ? t('world.one') : t('world.many', { count: count(n) }); };
  function under(event: PointerEvent | MouseEvent): Zone | null {
    if (zone || !lands || !continent || !(event.currentTarget instanceof HTMLElement)) return null;
    const box = event.currentTarget.getBoundingClientRect();
    return zoneAt(lands, continent, { left: ((event.clientX - box.left) / box.width) * 100, top: ((event.clientY - box.top) / box.height) * 100 });
  }
  function open(event: MouseEvent) {
    if (event.target instanceof Element && event.target.closest('a,button')) return;
    const found = under(event);
    if (found) go({ realm, zone: found.area });
  }

  // --- Beside the map ---
  let group = $state<number[]>([]); // the players of a number that was clicked on
  const together = $derived(players.filter((one) => group.includes(one.id)));
  $effect(() => {
    void place.zone;
    void place.continent;
    void place.player;
    group = [];
    floor = 0;
    pointed = null;
  });
  const zone_rows = $derived(continent ? continent.zones.map((one) => ({ zone: one, count: inZone.get(one.area) ?? 0 })).sort((a, b) => b.count - a.count) : []);

  // On a small screen, what was clicked for is under the map.
  let about = $state<HTMLElement>();
  $effect(() => {
    void place.player;
    if (group.length || place.player !== null) about?.scrollIntoView({ block: 'nearest', behavior: 'smooth' });
  });

  function key(event: KeyboardEvent) {
    if (event.key !== 'Escape' || event.defaultPrevented || document.querySelector('dialog[open]')) return;
    if (group.length) group = [];
    else if (zone && continent) go({ realm, continent: continent.map });
    else if (place.player !== null && continent) go({ realm, continent: continent.map });
  }

  let kicking = $state<Player | null>(null);
  async function kick(one: Player) {
    if (await order('player.kick', { realm, character: String(one.id) }, 'order.player.kicked', { name: one.name })) {
      go({ realm, zone: zone?.area ?? null, continent: zone ? null : (continent?.map ?? null) });
      people.hurry();
    }
  }
</script>

<svelte:window onkeydown={key} />

{#snippet line(one: Player, where = '')}
  <li><a class="line" href={target(one.id)}><Badge {one} {names} {where} /></a></li>
{/snippet}
{#snippet list(all: Player[], where?: (one: Player) => string)}
  <ul>{#each all.slice(0, rows_shown) as one (one.id)}{@render line(one, where?.(one))}{/each}</ul>
  {#if all.length > rows_shown}<p class="muted more">{t('world.others', { count: count(all.length - rows_shown) })} <a href={href({ realm, view: 'players' })}>{t('world.view.players')}</a></p>{/if}
{/snippet}

{#if names.command}
  <div class="panel lack">
    <h2>{t(names.missing ? 'data.missing' : 'world.no_maps', { version: number })}</h2>
    <p>{t('data.missing.do')}</p>
    <Missing version={number} command={names.command} />
  </div>
{/if}

<div class={['cols', { alone: !atlas }]}>
  {#if atlas && continent && picture}
    <section>
      <div class="chips">
        {#each atlas.continents as one (one.map)}
          <a class="chip" href={href({ realm, continent: one.map })} aria-current={one === continent ? 'true' : undefined}>{one.name} <em>{count(on(one.map).length)}</em></a>
        {/each}
        {#if zone}<a class="chip" aria-current="true" href={href({ realm, continent: continent.map })} title={t('world.back', { name: continent.name })}><Icon of="close" size={17} />{zone.name}</a>
          {#if zone.images.length > 1}{#each zone.images as one (one.floor)}<button class="chip" aria-pressed={one === picture} onclick={() => (floor = one.floor)}>{t('data.floor', { count: one.floor })}</button>{/each}{/if}
        {:else}<span class="muted hint">{t('world.click')}</span>{/if}
      </div>
      <!-- The keyboard has the same zones, as links, beside. -->
      <!-- svelte-ignore a11y_click_events_have_key_events, a11y_no_static_element_interactions -->
      <div class={['paint', { far: !zone, on_zone: !!pointed }]} bind:clientWidth={width} bind:clientHeight={height} onpointermove={(event) => (pointed = event.pointerType === 'mouse' ? under(event) : null)} onpointerleave={() => (pointed = null)} onclick={open}>
        <img src="/game/{names.version}/worldmap/{picture.image}.png" alt={t('data.map.of', { name: zone?.name ?? continent.name })} draggable="false" />
        {#if lit}<svg viewBox="0 0 100 100" preserveAspectRatio="none" aria-hidden="true"><path class="land" d={lit.land} /><path class="edge" d={lit.edge} /></svg>{/if}
        {#key picture.image}
          {#each dots as dot (dot.players[0]!.id)}
            {const one = $derived(dot.players[0]!)}
            {#if dot.players.length === 1}<a class="dot {side(one)}" style:left="{dot.at.left}%" style:top="{dot.at.top}%" href={target(one.id)}><span>{one.name}</span></a>
            {:else}<button class="dot many {sideOf(dot.players)}" style:left="{dot.at.left}%" style:top="{dot.at.top}%" aria-label={t('world.together', { count: count(dot.players.length) })} onclick={() => (group = dot.players.map((other) => other.id))}>{count(dot.players.length)}</button>{/if}
          {/each}
          {#if mine}<a class="dot mine {side(mine.player)}" style:left="{mine.at.left}%" style:top="{mine.at.top}%" href={target(mine.player.id)} aria-current="true"><span>{mine.player.name}</span></a>{/if}
        {/key}
        {#if pointed && !zone}<p class="name">{pointed.name}<small>{howMany(pointed.area)}</small></p>{/if}
        {#if zone}<a class="close" href={href({ realm, continent: continent.map })} aria-label={t('world.back', { name: continent.name })}><Icon of="close" size={20} /></a>{/if}
      </div>
      <p class="legend"><span><i class="alliance"></i>{t('world.alliance')}</span><span><i class="horde"></i>{t('world.horde')}</span><span><i class="both"></i>{t('world.both')}</span><span class="muted">{t('world.every')}</span></p>
      {#if atlas.redo}<details class="muted"><summary>{t('world.no_grid')}</summary><Missing version={number} command={atlas.redo} /></details>{/if}
    </section>
  {/if}

  <aside>
    {#if place.player !== null}
      <div class="panel" bind:this={about}>
        {#if chosen}
          <Badge one={chosen} {names} large />
          <dl>
            <dt>{t('world.where')}</dt><dd>{names.zone(chosen.zone)}</dd>
            <dt>{t('world.on')}</dt><dd>{names.on(chosen)}</dd>
            <dt>{t('world.position')}</dt><dd class="mono">{chosen.x} · {chosen.y} · {chosen.z}</dd>
            <dt>{t('world.account')}</dt><dd>{chosen.account}</dd>
            <dt>{t('world.since')}</dt><dd>{duration(Math.max(0, Math.floor(people.at / 1000) - chosen.entered_at))}</dd>
          </dl>
          <div class="acts">
            <button class="red" disabled={!live} onclick={() => (kicking = chosen)}><Icon of="logout" size={17} />{t('do.kick')}</button>
            <a class="chip" href={target(null)}>{t('detail.close')}</a>
          </div>
        {:else}<p class="muted">{t(people.players ? 'world.gone' : 'world.wait')}</p><a class="chip" href={target(null)}>{t('detail.close')}</a>{/if}
      </div>
    {:else if group.length}
      <div class="panel" bind:this={about}><h2>{t('world.together', { count: count(together.length) })}<button class="quiet" aria-label={t('detail.close')} onclick={() => (group = [])}><Icon of="close" size={18} /></button></h2>{@render list(together, (one) => names.zone(one.zone))}</div>
    {/if}
    {#if !people.players}<p class="panel muted">{t('world.wait')}</p>
    {:else if !atlas}
      <div class="panel"><h2>{t('world.playing')}</h2>{#if players.length}{@render list(players, (one) => names.zone(one.zone))}{:else}<p class="muted">{t('world.empty')}</p>{/if}</div>
    {:else if zone}
      <div class="panel"><h2>{zone.name}</h2>{#if seen.length}{@render list(seen.map((one) => one.player), (one) => (one.zone === zone.area ? '' : names.zone(one.zone)))}{:else}<p class="muted">{t('world.zone.empty')}</p>{/if}</div>
    {:else if continent}
      <div class="panel"><h2>{continent.name}</h2>
        <ul class="zones">{#each zone_rows as one (one.zone.area)}<li><a class="line" href={href({ realm, zone: one.zone.area })} onpointerenter={() => (pointed = one.zone)} onpointerleave={() => (pointed = null)} onfocus={() => (pointed = one.zone)} onblur={() => (pointed = null)}>{one.zone.name}<em class={{ some: one.count }}>{one.count || ''}</em></a></li>{/each}</ul>
      </div>
    {/if}
    {#if elsewhere.length}
      <div class="panel"><h2>{t('world.elsewhere')}</h2><p class="muted">{t('world.elsewhere.text')}</p>{@render list(elsewhere, (one) => `${names.zone(one.zone)} · ${names.map(one.map)}`)}</div>
    {/if}
  </aside>
</div>

{#if kicking}
  {const one = $derived(kicking)}
  <Confirm title={t('ask.kick', { name: one.name })} text={t('ask.kick.text')} action={t('do.kick')} red
    onanswer={(yes) => {
      const who = one;
      kicking = null;
      if (yes) void kick(who);
    }} />
{/if}

<style>
  .cols { display: grid; grid-template-columns: minmax(0, 1fr) 380px; gap: 16px; align-items: start; }
  .alone { grid-template-columns: minmax(0, 760px); }
  .lack { max-width: 900px; margin-bottom: 16px; }
  .lack p { margin: 0 0 8px; }
  .chips { margin-bottom: 12px; }
  .chip em { font-style: normal; color: var(--muted); font-weight: 500; }
  .hint { margin-left: 6px; font-size: 15px; }
  /* Its colors are the client's, whatever the theme. */
  .paint { position: relative; aspect-ratio: 3 / 2; max-height: max(360px, calc(100vh - 210px)); max-width: 100%; margin: auto; border-radius: 16px; overflow: hidden; background: #0e0e12; color: #fff; }
  .paint img { position: absolute; inset: 0; width: 100%; height: 100%; display: block; filter: brightness(0.8) saturate(0.9); }
  .paint svg { position: absolute; inset: 0; width: 100%; height: 100%; pointer-events: none; }
  .land { fill: #c4a7f5; fill-opacity: 0.26; }
  .edge { fill: none; stroke: #e0cfff; stroke-width: 2; vector-effect: non-scaling-stroke; stroke-linecap: round; }
  .on_zone { cursor: pointer; }
  .dot { position: absolute; z-index: 2; transform: translate(-50%, -50%); width: 17px; height: 17px; padding: 0; border: 2px solid #fff; border-radius: 50%; background: var(--c); box-shadow: 0 1px 6px #000c; transition: left 1.9s linear, top 1.9s linear; }
  .dot span { position: absolute; left: 50%; top: 18px; transform: translateX(-50%); color: #fff; font-size: 13px; font-weight: 700; white-space: nowrap; text-shadow: 0 1px 3px #000, 0 0 6px #000, 0 0 2px #000; }
  .dot:is(:hover, :focus-visible, .mine) { z-index: 4; box-shadow: 0 0 0 5px color-mix(in srgb, var(--c) 45%, transparent), 0 1px 6px #000; }
  .dot:focus-visible { outline: 2px solid #fff; outline-offset: 5px; }
  .far .dot:not(:hover, :focus-visible, .mine) span { display: none; }
  .many { width: auto; min-width: 32px; height: 32px; padding: 0 9px; border-radius: 20px; font-weight: 750; font-size: 15px; color: #17171b; }
  .many:hover { background: var(--c); }
  .alliance { --c: #6aa6ff; }
  .horde { --c: #ff7676; }
  .both { --c: #ffc24d; }
  .name { position: absolute; z-index: 5; left: 14px; top: 12px; margin: 0; padding: 7px 13px; border-radius: 10px; background: #17171be6; font-weight: 700; pointer-events: none; }
  .name small { margin-left: 9px; color: #b9b3c6; font-weight: 500; font-size: 14px; }
  .close { position: absolute; z-index: 5; right: 12px; top: 12px; width: 40px; height: 40px; display: grid; place-items: center; border-radius: 11px; background: #17171be6; color: #fff; }
  .close:hover { background: #2b2b33; }
  .close:focus-visible, .line:focus-visible { outline: 2px solid var(--focus); outline-offset: 2px; }
  .legend { display: flex; flex-wrap: wrap; gap: 6px 18px; margin: 12px 0 0; font-size: 14.5px; }
  .legend i { display: inline-block; width: 12px; height: 12px; margin-right: 7px; border-radius: 50%; background: var(--c); }
  .legend .muted { margin-left: auto; }
  details { margin-top: 10px; font-size: 14.5px; }
  summary { cursor: pointer; }
  aside { display: grid; gap: 14px; min-width: 0; }
  aside h2 { display: flex; align-items: center; justify-content: space-between; gap: 10px; }
  aside .panel > p { margin: 0 0 8px; }
  ul { list-style: none; margin: 0 -8px; padding: 0; max-height: 46vh; overflow: auto; }
  .line { display: flex; align-items: center; justify-content: space-between; gap: 12px; padding: 7px 8px; border-radius: 10px; color: inherit; text-decoration: none; }
  .line:hover { background: var(--surface-hover); }
  .zones { max-height: 66vh; }
  .zones em { font-style: normal; font-weight: 700; }
  .more { margin: 8px 0 0; font-size: 14.5px; }
  .more a { color: var(--accent); }
  dl { display: grid; grid-template-columns: auto minmax(0, 1fr); gap: 8px 14px; margin: 16px 0; font-size: 15px; }
  dt { color: var(--muted); }
  dd { margin: 0; text-align: right; font-weight: 600; overflow-wrap: anywhere; }
  dd.mono { font-size: 14px; }
  .acts .chip { border-radius: 9px; font-size: 16px; }
  @media (max-width: 1350px) { .cols { grid-template-columns: minmax(0, 1fr); } .paint { max-height: none; } ul, .zones { max-height: 320px; } }
  @media (prefers-reduced-motion: reduce) { .dot { transition: none; } }
</style>
