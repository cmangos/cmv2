<script lang="ts">
  // What happened to the services, the last first.
  import { clock, none } from '../lib/format.ts';
  import { t, type Key } from '../lib/i18n.svelte.ts';
  import type { Event } from './model.ts';
  import Sign from './Sign.svelte';

  let { events }: { events: Event[] } = $props();
  const tones = { crashed: 'bad', started: 'ok', stopped: 'off' } as const;
</script>

<section class="panel" aria-label={t('events.title')}>
  <h2>{t('events.title')}</h2>
  {#if events.length === 0}<p class="muted">{t('detail.nothing')}</p>{/if}
  <ol>
    {#each events as event, i (`${event.service}:${event.at}:${i}`)}
      {const tone = $derived(tones[event.event])}
      <li>
        <time>{clock(event.at * 1000)}</time>
        <svg class={tone} viewBox="-10 -10 20 20" width="15" height="15"><Sign {tone} /></svg>
        <span><b>{t(`node.${event.service}` as Key)}</b> · {t(`event.${event.event}`)}{event.event === 'crashed' ? ` (${t('event.code', { code: event.exit_code ?? none })})` : ''}</span>
        {#if event.detail && event.event === 'crashed'}<span class="detail">{event.detail}</span>{/if}
      </li>
    {/each}
  </ol>
</section>

<style>
  ol { list-style: none; margin: 0; padding: 0; display: grid; gap: 10px; }
  li { display: grid; grid-template-columns: auto 15px minmax(0, 1fr); gap: 10px; align-items: center; font-size: 15px; }
  time { color: var(--muted); font-size: 14px; font-variant-numeric: tabular-nums; }
  .detail { grid-column: 3; color: var(--muted); font-size: 14px; overflow-wrap: anywhere; }
  p { margin: 0; }
</style>
