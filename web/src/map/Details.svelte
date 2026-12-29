<script lang="ts">
  // All that is known of one box.
  import { count, duration, memory, none, when } from '../lib/format.ts';
  import { t, type Key } from '../lib/i18n.svelte.ts';
  import type { Box } from './model.ts';
  import type { Supervisor } from './types.ts';
  import Icon from '../lib/Icon.svelte';
  import Actions from './Actions.svelte';
  import BaseLine from './BaseLine.svelte';
  import State from './State.svelte';

  let { box, halted, live, onselect }: { box: Box; halted: boolean; live: boolean; onselect: (id: string) => void } = $props();

  const versions: Record<string, string> = { classic: '1.12.1', tbc: '2.4.3', wotlk: '3.3.5a' };

  const service = $derived(box.service);
  const clients = $derived(box.clients);
  const reset = $derived(box.id === 'supervisor' ? (service as Supervisor).reset : undefined);
  const title = $derived(t(`node.${box.id}` as Key));

  const why = $derived.by(() => {
    if (clients) return clients.not_listening;
    // What the supervisor knows of its end, rather than that nobody answers. "ready" says nothing more than its state.
    return service?.detail && service.detail !== service.state ? service.detail : box.tone === 'off' ? undefined : service?.why; // stopped on purpose: no wonder that it is not there
  });

  const rows = $derived.by((): [string, string, boolean?][] => {
    if (clients)
      return [
        [t('detail.address'), clients.port === undefined ? none : `${clients.address}:${clients.port}`, true],
        [t('metric.connected'), count(clients.open)],
        [t('metric.queue'), count(clients.waiting)],
        [t('metric.arrivals'), count(clients.per_second)],
        [t('metric.logins'), count(clients.logins)],
        [t('metric.reconnects'), count(clients.reconnects)],
        [t('metric.wrong'), count(clients.wrong_passwords)],
        [t('metric.refused'), count(clients.refused)],
      ];
    const out: [string, string, boolean?][] = [
      [t('metric.memory'), memory(service?.memory_kb)],
      [t('metric.uptime'), duration(service?.uptime)],
      [t('detail.pid'), service?.pid === undefined ? none : String(service.pid)],
      [t('detail.version'), service?.version ?? none],
    ];
    if (reset) out.push([t('detail.era'), count(Math.max(0, reset.era - 1))]);
    if (box.id !== 'supervisor')
      out.push(
        [t('detail.since'), when(service?.changed_at)],
        [t('metric.restarts'), count(service?.restarts)],
        [t('metric.failures'), count(service?.failures)],
        [t('detail.link'), service?.link ? t(`link.${service.link}`) : none],
      );
    if (box.id === 'relay')
      out.push([t('metric.at_characters'), count(service?.at_characters)], [t('metric.sessions'), count(service?.sessions)], [t('metric.turned_away'), count(service?.turned_away)]);
    if (box.id === 'map') out.push([t('metric.in_world'), count(service?.players)], [t('metric.entered'), count(service?.entered)]);
    if (box.id === 'web') out.push([t('metric.pages'), count(service?.pages)]);
    return out;
  });
</script>

<section class="panel details {box.id}" aria-label={title}>
  <header>
    <span class="tile"><Icon of={box.id} size={24} /></span>
    <div><h2>{title}</h2><span class="muted">{t(`role.${box.id}` as Key)}</span></div>
    <State tone={box.tone} state={box.state} />
  </header>
  {#if service?.held}<p class="note">{halted ? t('detail.halted') : t('detail.held')}</p>{/if}
  {#if service?.given_up}<p class="note">{t('detail.given_up')}</p>{/if}
  {#if service?.memory_alarm}<p class="note">{t('detail.memory_alarm')}</p>{/if}
  {#each service?.no_creation ?? [] as lacks (lacks.version)}
    <h3>{t('state.no_creation')} ({versions[lacks.version] ?? lacks.version})</h3>
    <p class="said">{lacks.why_not}</p>
  {/each}
  {#each service?.lacks ?? [] as lacks (lacks.name)}
    <h3>{t('detail.lacks')} ({lacks.name})</h3>
    <p class="said">{lacks.why_not}</p>
  {/each}
  {#if why}
    <h3>{t('detail.why')}</h3>
    <p class="said">{why}</p>
  {/if}

  <dl>
    {#each rows as [name, value, is_code] (name)}
      <dt>{name}</dt>
      <dd class={{ mono: is_code }}>{value}</dd>
    {/each}
  </dl>

  {#if box.databases.length}
    <h3>{t('detail.databases')}</h3>
    <div class="bases">{#each box.databases as base (base.database.path)}<BaseLine {base} selected="" {onselect} />{/each}</div>
  {/if}
  {#if !clients && box.id !== 'supervisor' && !halted}<div class="ask"><Actions {box} {live} /></div>{/if}
</section>

<style>
  .ask { margin-top: 18px; }
  header { display: flex; align-items: center; gap: 12px; margin-bottom: 12px; }
  header > div { flex: 1; min-width: 0; }
  header h2 { font-size: 20px; margin: 0; line-height: 1.2; }
  h3 { font-size: 14px; font-weight: 600; color: var(--muted); margin: 16px 0 8px; }
  .tile { width: 46px; height: 46px; border-radius: 12px; display: grid; place-items: center; flex: none; color: var(--own); background: color-mix(in srgb, var(--own) 20%, transparent); }
  .note { margin: 8px 0; }
  .said { font-family: var(--mono); font-size: 13.5px; margin: 0; overflow-wrap: anywhere; color: var(--text-2); }
  dl { display: grid; grid-template-columns: minmax(0, 1fr) fit-content(65%); gap: 6px 16px; margin: 0; font-size: 15px; }
  dt { color: var(--muted); }
  dd { margin: 0; text-align: right; font-variant-numeric: tabular-nums; overflow-wrap: anywhere; font-weight: 600; }
  dd.mono { font-size: 14px; }
  .bases { border: 1px solid var(--line); border-top: 0; border-radius: 10px; overflow: hidden; }
</style>
