<script lang="ts">
  // A database in one line: what it is kept in, what it holds, how it is. A click tells the rest.
  import { micros } from '../lib/format.ts';
  import { t } from '../lib/i18n.svelte.ts';
  import Engine from './Engine.svelte';
  import { idOf, shortPlace, type Base } from './model.ts';
  import State from './State.svelte';

  let { base, selected, onselect }: { base: Base; selected: string; onselect: (id: string) => void } = $props();

  const id = $derived(idOf(base.database));
  const names = $derived(base.database.realms?.map((realm) => realm.name ?? t('detail.realm', { id: realm.realm })).join(', '));
</script>

<button class={["base", { selected: selected === id }]} onclick={() => onselect(id)} aria-pressed={selected === id}>
  <Engine of={base.database.engine} />
  <span class="place">{names || shortPlace(base.database.path)}</span>
  {#if base.tone !== 'ok'}<State tone={base.tone} state={base.state} />
  {:else if base.database.commit_us_p50 !== undefined}<em title={t('metric.commit')}>{micros(base.database.commit_us_p50)}</em>{/if}
</button>

<style>
  .base { display: flex; flex-wrap: wrap; align-items: center; gap: 3px 9px; width: 100%; padding: 8px 14px; border: 0; border-top: 1px solid var(--line); border-radius: 0; background: var(--surface-dim); color: var(--text); font-size: 15px; text-align: left; }
  .base:hover { background: var(--surface-hover); }
  .base.selected { background: color-mix(in srgb, var(--own) 26%, var(--surface-dim)); }
  .base:focus-visible { outline-offset: -3px; }
  .place { flex: 1 1 100px; min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  em { font-style: normal; font-size: 14px; color: var(--muted); white-space: nowrap; }
</style>
