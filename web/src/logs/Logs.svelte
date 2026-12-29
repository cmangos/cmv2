<script lang="ts">
  // What the services say, the latest first. A text here comes from anywhere, the name typed by a stranger too: always a text.
  import type { LogLine } from '../lib/api.ts';
  import { count } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { has, language, t, type Key } from '../lib/i18n.svelte.ts';
  import Pick from '../lib/Pick.svelte';
  import { follow, logs } from './logs.svelte.ts';

  let { live, paused = $bindable() }: { live: boolean; paused: boolean } = $props();

  const services = ['all', 'supervisor', 'login', 'store', 'social', 'relay', 'map', 'web'] as const;
  const levels = ['problems', 'all', 'detail'] as const;
  let service = $state<string>('all');
  let level = $state<(typeof levels)[number]>('all');
  let text = $state('');
  let shown = $state(300);
  $effect(() => follow(level === 'detail'));
  // One the page does not know yet has its place as well.
  const others = $derived([...new Set(logs.lines.map((one) => one.from))].filter((one) => !(services as readonly string[]).includes(one)));

  let stopped_at = $state(0); // paused: the number of the last line shown
  $effect(() => {
    if (!paused) stopped_at = logs.lines.at(-1)?.n ?? 0;
  });
  const wanted = $derived.by(() => {
    const words = text.trim().toLowerCase();
    return (one: LogLine) =>
      (service === 'all' || one.from === service) &&
      (level === 'detail' || (level === 'problems' ? one.level === 'error' || one.level === 'warning' : ['error', 'warning', 'info'].includes(one.level))) &&
      (!words || one.text.toLowerCase().includes(words));
  });
  const found = $derived(logs.lines.filter(wanted));
  const seen = $derived(paused ? found.filter((one) => one.n <= stopped_at) : found);
  const fresh = $derived(found.length - seen.length);
  const latest = $derived(seen.slice(-shown).reverse());

  const nameOf = (from: string) => (has(`node.${from}`) ? t(`node.${from}` as Key) : from);
  const time = (at: number) => new Date(at).toLocaleTimeString(language.code, { hour12: false });
  const day = (at: number) => new Date(at).toLocaleDateString(language.code, { weekday: 'long', day: 'numeric', month: 'long' });
</script>

<div class={['logs', { stale: !live }]}>
  <div class="tools">
    <label class="search"><Icon of="search" size={19} /><input type="search" bind:value={text} placeholder={t('logs.search')} aria-label={t('logs.search')} spellcheck="false" autocomplete="off" /></label>
    <Pick label={t('logs.level')} values={levels} name={(one) => t(`logs.level.${one}` as Key)} bind:value={level} />
    <span class="grow"></span>
    <button class="pause" onclick={() => (paused = !paused)}><Icon of={paused ? 'start' : 'pause'} size={17} />{paused ? (fresh ? t('logs.resume.new', { count: count(fresh) }) : t('logs.resume')) : t('logs.pause')}</button>
  </div>
  <div class="chips" role="radiogroup" aria-label={t('logs.service')}>
    {#each [...services, ...others] as one (one)}
      <button class="chip {one}" role="radio" aria-checked={service === one} onclick={() => (service = one)}>
        {#if one !== 'all'}<span class="own"><Icon of={one} size={17} /></span>{/if}{one === 'all' ? t('logs.every') : nameOf(one)}
      </button>
    {/each}
  </div>
  {#if logs.error}<div class="banner bad" role="alert"><p>{logs.error}</p></div>
  {:else if logs.read && !logs.following && live}<div class="banner warn" role="status"><p>{t('logs.away')}</p></div>{/if}

  {#if latest.length}
    <div class="log" role="log" aria-live="off">
      {#each latest as one, i (one.n)}
        {#if i > 0 && day(one.at) !== day(latest[i - 1]!.at)}<p class="day">{day(one.at)}</p>{/if}
        <div class="line {one.level === 'error' ? 'bad' : one.level === 'warning' ? 'warn' : ''}">
          <time title={day(one.at)}>{time(one.at)}</time>
          <span class="who own {one.from}"><Icon of={one.from} size={15} />{nameOf(one.from)}</span>
          <span class={['text', { fine: !['error', 'warning', 'info'].includes(one.level) }]}>
            {#if one.level === 'error' || one.level === 'warning'}<b class="level">{t(`logs.${one.level}`)}</b>{/if}
            {#if one.missing}<i>{t('logs.missing', { count: count(one.missing) })}</i>{:else}{one.text}{/if}
          </span>
        </div>
      {/each}
      {#if seen.length > latest.length}<button class="more" onclick={() => (shown += 1000)}>{t('logs.older', { count: count(seen.length - latest.length) })}</button>
      {:else}<p class="day">{t(logs.lost ? 'logs.lost' : 'logs.start')}</p>{/if}
    </div>
  {:else}
    <p class="splash">{t(!logs.read ? 'logs.wait' : logs.lines.length ? 'logs.none' : 'logs.empty')}</p>
  {/if}
</div>

<style>
  .logs { display: grid; gap: 12px; }
  .stale { filter: saturate(0.15); opacity: 0.6; }
  .grow { flex: 1; }
  .pause { display: inline-flex; align-items: center; gap: 8px; font-weight: 600; padding: 8px 13px; }
  .own { color: var(--own, var(--muted)); display: inline-flex; }
  .log { padding: 8px 10px; border: 1px solid var(--line); border-radius: 14px; background: var(--surface-dim); font: 14.5px/1.65 var(--mono); }
  .line { display: grid; grid-template-columns: 84px 150px minmax(0, 1fr); padding: 2px 8px; border-radius: 6px; }
  .line.warn { background: color-mix(in srgb, var(--warn) 9%, transparent); }
  .line.bad { background: color-mix(in srgb, var(--bad) 13%, transparent); }
  time { color: var(--muted); }
  .who { align-items: center; gap: 8px; font-weight: 600; font-family: var(--sans); font-size: 14.5px; align-self: start; min-height: 1.65em; }
  .text { overflow-wrap: anywhere; white-space: pre-wrap; }
  .fine, .text i { color: var(--muted); }
  .level { color: var(--tone); margin-right: 6px; }
  .day { margin: 6px 0; text-align: center; color: var(--muted); font-family: var(--sans); }
  .more { display: block; margin: 10px auto; font-family: var(--sans); }
  @media (max-width: 800px) { .line { grid-template-columns: 84px minmax(0, 1fr); } .text { grid-column: 1 / 3; } }
</style>
