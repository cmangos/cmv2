<script lang="ts">
  // All that is known of one database.
  import { count, micros } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { t, type Key } from '../lib/i18n.svelte.ts';
  import Engine from './Engine.svelte';
  import { shortPlace, type Base } from './model.ts';
  import Sign from './Sign.svelte';
  import State from './State.svelte';

  let { base, onselect }: { base: Base; onselect: (id: string) => void } = $props();

  const database = $derived(base.database);
  const expansions = ['1.12.1', '2.4.3', '3.3.5a'];
  const rows = $derived<[string, string][]>(
    database.owner === 'supervisor' // it keeps no count of what it writes
      ? []
      : [
          [t('metric.waiting'), count(database.waiting)],
          [t('metric.writes'), count(database.per_second)],
          [t('metric.commit'), micros(database.commit_us_p50)],
          [t('metric.commit99'), micros(database.commit_us_p99)],
          [t('metric.failed'), count(database.failed)],
        ],
  );
</script>

<section class="panel {database.owner}" aria-label={shortPlace(database.path)}>
  <button class="back" onclick={() => onselect(database.owner)}>← {t(`node.${database.owner}` as Key)}</button>
  <header>
    <span class="tile"><Icon of="store" size={24} /></span>
    <h2>{shortPlace(database.path)}</h2>
    <State tone={base.tone} state={base.state} />
  </header>
  <p class="place"><Engine of={database.engine} /> <span class="mono">{database.path}</span></p>
  {#if database.detail}<p class="mono">{database.detail}</p>{/if}
  {#if rows.length}
    <dl>{#each rows as [name, value] (name)}<dt>{name}</dt><dd>{value}</dd>{/each}</dl>
  {/if}
  {#if database.realms}
    <h3>{t('nav.realms')}</h3>
    {#if database.common}<p class="muted">{t('detail.common')}</p>{/if}
    <ul>
      {#each database.realms as realm (realm.realm)}
        {const tone = $derived(realm.ready === undefined ? 'unknown' : realm.ready ? 'ok' : 'bad')}
        <li>
          <svg class={tone} viewBox="-10 -10 20 20" width="16" height="16"><Sign {tone} /></svg>
          <span><b>{realm.name ?? t('detail.realm', { id: realm.realm })}</b> · {expansions[realm.expansion] ?? realm.expansion}</span>
          {#if realm.why_not}<span class="why mono">{realm.why_not}</span>{/if}
        </li>
      {:else}<li class="muted">{t('role.no_realm')}</li>
      {/each}
    </ul>
  {/if}
</section>

<style>
  .back { border: 0; background: none; padding: 2px 6px; margin: -6px 0 8px -6px; color: var(--muted); font-size: 14px; }
  .back:hover { color: var(--text); background: var(--surface-hover); }
  header { display: flex; align-items: center; gap: 12px; }
  header h2 { flex: 1; min-width: 0; margin: 0; font-size: 20px; line-height: 1.2; overflow-wrap: anywhere; }
  .tile { width: 46px; height: 46px; border-radius: 12px; display: grid; place-items: center; flex: none; color: var(--own); background: color-mix(in srgb, var(--own) 20%, transparent); }
  .mono { font-size: 13.5px; overflow-wrap: anywhere; color: var(--text-2); }
  .place { display: grid; justify-items: start; gap: 6px; }
  h3 { font-size: 14px; font-weight: 600; color: var(--muted); margin: 18px 0 8px; }
  p { margin: 14px 0; }
  h3 + p { margin: 0 0 8px; font-size: 14px; }
  dl { display: grid; grid-template-columns: minmax(0, 1fr) auto; gap: 6px 16px; margin: 0; font-size: 15px; }
  dt { color: var(--muted); }
  dd { margin: 0; text-align: right; font-variant-numeric: tabular-nums; font-weight: 600; }
  ul { list-style: none; margin: 0; padding: 0; display: grid; gap: 8px; font-size: 15px; }
  li { display: grid; grid-template-columns: 16px minmax(0, 1fr); gap: 2px 9px; align-items: center; }
  li.muted { display: block; }
  .why { grid-column: 2; }
</style>
