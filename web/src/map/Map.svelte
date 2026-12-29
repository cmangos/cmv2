<script lang="ts">
  // The living map of the server: the way of a player from left to right, under the supervisor that watches it.
  import { count, duration, memory } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { t, type Key } from '../lib/i18n.svelte.ts';
  import BaseLine from './BaseLine.svelte';
  import Engine from './Engine.svelte';
  import { type Base, type Box, type Drawing, type Edge } from './model.ts';
  import State from './State.svelte';

  let { drawing, stale, selected, onselect }: { drawing: Drawing; stale: boolean; selected: string; onselect: (id: string) => void } = $props();

  // The two or three numbers that matter.
  function figures(box: Box): [string, Key][] {
    const { clients, databases, service } = box;
    const sum = (of: (base: Base) => number | undefined) =>
      databases.some((one) => of(one) !== undefined) ? databases.reduce((all, one) => all + (of(one) ?? 0), 0) : undefined;
    const size: [string, Key] = [memory(service?.memory_kb), 'metric.memory'];
    if (service?.memory_kb === undefined && service?.uptime === undefined && !clients) return []; // it does not run
    if (box.id === 'store') return [[count(sum((one) => one.database.per_second)), 'metric.writes'], [count(sum((one) => one.database.waiting)), 'metric.queue'], size];
    if (box.id === 'relay') return [[count(service?.at_characters), 'metric.at_characters'], size];
    if (box.id === 'map') return [[count(service?.players), 'metric.in_world'], size];
    return [[duration(service?.uptime), 'metric.uptime'], size];
  }
  const players = (box: Box): [Key, number | undefined][] => [
    ['metric.logins', box.clients?.logins], ['metric.reconnects', box.clients?.reconnects], ['metric.wrong', box.clients?.wrong_passwords], ['metric.refused', box.clients?.refused],
  ];

  // The lines go from box to box, wherever the page puts them.
  let field = $state<HTMLDivElement>();
  let paths = $state<{ d: string; x: number; y: number; edge: Edge }[]>([]);
  function measure() {
    if (!field) return;
    const zero = field.getBoundingClientRect();
    const place = (id: string) => field!.querySelector(`[data-box="${id}"]`)?.getBoundingClientRect();
    paths = drawing.edges.flatMap((edge) => {
      const a = place(edge.from);
      const b = place(edge.to);
      if (!a || !b) return [];
      const beside = b.left > a.right;
      const from = beside ? [a.right, (Math.max(a.top, b.top) + Math.min(a.bottom, b.bottom)) / 2] : [(a.left + a.right) / 2, a.bottom];
      const to = beside ? [b.left, from[1]!] : [from[0]!, b.top];
      const [x1, y1, x2, y2] = [from[0]! - zero.left, from[1]! - zero.top, to[0]! - zero.left, to[1]! - zero.top];
      return [{ d: `M${x1} ${y1}L${x2} ${y2}`, x: (x1 + x2) / 2, y: (y1 + y2) / 2, edge }];
    });
  }
  $effect(() => {
    if (!field) return;
    const watch = new ResizeObserver(measure);
    watch.observe(field);
    return () => watch.disconnect();
  });
  $effect(measure);
</script>

{#snippet side(box: Box)}
  <button class={["beside", box.id, { selected: selected === box.id }]} onclick={() => onselect(box.id)} aria-pressed={selected === box.id}>
    <span class="tile"><Icon of={box.id} size={20} /></span>
    <b>{t(`node.${box.id}` as Key)}</b>
    <span class="role">{t(`role.${box.id}` as Key)}</span>
    {#each box.databases as base (base.database.path)}<Engine of={base.database.engine} />{/each}
    <State tone={box.tone} state={box.state} />
  </button>
{/snippet}

<div class={["net", { stale }]} role="group" aria-label={t('map.label')}>
  <div class="top">
    {@render side(drawing.supervisor)}
    {#if drawing.web}{@render side(drawing.web)}{/if}
  </div>
  <div class="field" bind:this={field}>
    <svg class="lines" aria-hidden="true">
      {#each paths as { d, x, y, edge } (edge.kind)}
        <g class="{edge.line} {edge.to}">
          <path class="line" {d} />
          {#if edge.active && !stale}<path class="flow" {d} />{/if}
          {#if edge.line === 'down'}<g transform="translate({x} {y})"><circle r="10" class="knot" /><path d="M-4-4L4 4M4-4L-4 4" class="cross" /></g>{/if}
        </g>
      {/each}
    </svg>
    {#each drawing.boxes as box (box.id)}
      <div class={["box", box.id, `is-${box.tone}`, { selected: selected === box.id }]} data-box={box.id}>
        <button class="main" onclick={() => onselect(box.id)} aria-pressed={selected === box.id}>
          <span class="head">
            <span class="tile"><Icon of={box.id} size={24} /></span>
            <span class="title"><b>{t(`node.${box.id}` as Key)}</b><span class="role">{t(`role.${box.id}` as Key)}</span></span>
          </span>
          <span class="status"><State tone={box.tone} state={box.state} /></span>
          {#if box.clients}
            <span class="big">{count(box.clients.open)}</span>
            <span class="role center">{t('metric.connected')}</span>
            <span class="list">{#each players(box) as [name, value] (name)}<span>{t(name)}<b>{count(value)}</b></span>{/each}</span>
          {:else}
            <span class="figures">{#each figures(box) as [value, name] (name)}<span><b>{value}</b>{t(name)}</span>{/each}</span>
          {/if}
        </button>
        {#each box.databases as base (base.database.path)}<BaseLine {base} {selected} {onselect} />{/each}
      </div>
    {/each}
  </div>
  <ul class="said">
    {#each drawing.edges as edge (edge.kind)}<li>{t(`link.${edge.kind}`, { state: t(`link.${edge.line}`) })}</li>{/each}
  </ul>
</div>

<style>
  .net { background: var(--side); border: 1px solid var(--line); border-radius: 18px; overflow: hidden; }
  .stale { filter: saturate(0.15); opacity: 0.6; }
  .beside, .main { border-radius: 14px; text-align: left; padding: 0; color: var(--text); }
  .tile { width: 46px; height: 46px; border-radius: 12px; display: grid; place-items: center; flex: none; color: var(--own); background: color-mix(in srgb, var(--own) 20%, transparent); }
  .role { color: var(--muted); font-size: 14px; }

  .top { display: flex; flex-wrap: wrap; justify-content: space-between; gap: 8px; padding: 10px 14px; background: var(--surface); border-bottom: 1px solid var(--line); }
  .beside { display: flex; align-items: center; flex-wrap: wrap; gap: 6px 11px; padding: 6px 12px 6px 6px; border: 1.5px solid transparent; background: none; }
  .beside .tile { width: 36px; height: 36px; border-radius: 10px; }

  .field { position: relative; display: grid; grid-template-columns: 0.8fr 1fr 1fr 1fr; gap: 56px; padding: 26px 24px 28px; }
  .lines { position: absolute; inset: 0; width: 100%; height: 100%; pointer-events: none; }
  .main { flex: 1; display: flex; flex-direction: column; border: 0; border-radius: 0; background: none; }
  .main:focus-visible { outline-offset: -3px; }
  .box { position: relative; display: flex; flex-direction: column; min-width: 0; border-radius: 14px; border: 1.5px solid var(--line-strong); background: var(--surface); overflow: hidden; }
  .box.relay { grid-column: 2; } /* under login, the map beside it */
  :is(.main, .beside):hover { background: var(--surface-hover); }
  :is(.box, .beside).selected { border-color: var(--own); }
  .box.selected { box-shadow: 0 0 0 3px color-mix(in srgb, var(--own) 28%, transparent); }
  .box.is-warn { border-color: var(--warn); }
  .box.is-bad { border-color: var(--bad); }
  .head { display: flex; align-items: center; gap: 12px; padding: 14px 14px 6px; }
  .title { min-width: 0; }
  .title b { display: block; font-size: 18px; line-height: 1.2; }
  .title .role { display: block; line-height: 1.3; }
  .status { padding: 2px 14px 6px; }
  .figures { display: flex; flex-wrap: wrap; gap: 6px 20px; padding: 2px 14px 14px; font-size: 14px; color: var(--muted); }
  .figures b { display: block; font-size: 20px; line-height: 1.25; color: var(--text); white-space: nowrap; }
  .big { font-size: 48px; font-weight: 750; line-height: 1.1; text-align: center; margin-top: auto; }
  .center { text-align: center; }
  .list { display: grid; gap: 4px; padding: 10px 14px 14px; margin-bottom: auto; font-size: 14px; color: var(--text-2); }
  .list > span { display: flex; justify-content: space-between; gap: 8px; }

  .line { fill: none; stroke: var(--own); stroke-width: 3; opacity: 0.6; }
  .down .line { stroke: var(--bad); stroke-dasharray: 7 6; opacity: 1; }
  .unknown .line { stroke: var(--faint); stroke-dasharray: 2 7; stroke-linecap: round; opacity: 1; }
  .knot { fill: var(--side); stroke: var(--bad); stroke-width: 2; }
  .cross { stroke: var(--bad); stroke-width: 2.4; stroke-linecap: round; }
  .flow { fill: none; stroke: var(--own); stroke-width: 6; stroke-linecap: round; stroke-dasharray: 0.1 15.9; animation: flow 0.9s linear infinite; }
  @keyframes flow { to { stroke-dashoffset: -16; } }
  @media (prefers-reduced-motion: reduce) { .flow { animation: none; } }
  .said { position: absolute; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%); }
  @media (max-width: 1500px) { .field { gap: 34px; padding: 22px 16px; } }
  @media (max-width: 1240px) { .field { grid-template-columns: minmax(0, 1fr); gap: 30px; } .box.relay { grid-column: 1; } }
</style>
