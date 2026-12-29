<script lang="ts">
  // Who plays now, as a list; each leads to its place on the map.
  import { count, duration } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { t } from '../lib/i18n.svelte.ts';
  import type { Names } from './atlas.svelte.ts';
  import Badge from './Badge.svelte';
  import type { People } from './people.svelte.ts';
  import { go, href } from './place.svelte.ts';
  import type { Player } from './types.ts';

  let { people, names, realm }: { people: People; names: Names; realm: number } = $props();

  const page = 100;
  let text = $state('');
  let shown = $state(page);
  // Without the accents: "eo" finds "Éowyn".
  const plain = (one: string) => one.normalize('NFD').replace(/\p{M}/gu, '').toLowerCase();
  const wanted = $derived(plain(text.trim()));
  const found = $derived(
    (people.players ?? [])
      .filter((one) => !wanted || [one.name, one.account, names.zone(one.zone), names.map(one.map)].some((words) => plain(words).includes(wanted)))
      .sort((a, b) => a.name.localeCompare(b.name)),
  );
  $effect(() => {
    void wanted;
    shown = page;
  });
  const to = (one: Player) => ({ realm, player: one.id });
  function open(event: MouseEvent, one: Player) {
    if (!(event.target instanceof Element && event.target.closest('a')) && !getSelection()?.toString()) go(to(one));
  }
</script>

<div class="tools">
  <label class="search"><Icon of="search" size={19} /><input type="search" bind:value={text} placeholder={t('world.search')} aria-label={t('world.search')} maxlength="64" spellcheck="false" autocomplete="off" /></label>
  {#if people.players && wanted}<span class="muted">{found.length === 1 ? t('world.one') : t('world.many', { count: count(found.length) })}</span>{/if}
</div>
<div class="panel list">
  {#if found.length}
    <table>
      <thead><tr><th>{t('world.player')}</th><th class="far">{t('world.account')}</th><th>{t('world.where')}</th><th class="far">{t('world.since')}</th></tr></thead>
      <tbody>
        {#each found.slice(0, shown) as one (one.id)}
          <!-- The link in it is for the keyboard. -->
          <tr onclick={(event) => open(event, one)}>
            <td><a href={href(to(one))}><Badge {one} {names} /></a></td>
            <td class="far">{one.account}</td>
            <td><b>{names.zone(one.zone)}</b><small>{names.map(one.map)}</small></td>
            <td class="far">{duration(Math.max(0, Math.floor(people.at / 1000) - one.entered_at))}</td>
          </tr>
        {/each}
      </tbody>
    </table>
    {#if found.length > shown}<button class="more" onclick={() => (shown += page)}>{t('do.more')}</button>{/if}
  {:else}<p class="splash">{t(!people.players ? 'world.wait' : wanted ? 'world.none' : 'world.empty')}</p>{/if}
</div>

<style>
  .tools { margin-bottom: 14px; }
  .list { padding: 4px 0; overflow: hidden; }
  tbody tr { cursor: pointer; }
  a { display: block; color: inherit; text-decoration: none; }
  a:focus-visible { outline: 2px solid var(--focus); outline-offset: 3px; border-radius: 8px; }
  td b, td small { display: block; }
  td b { font-weight: 600; }
  td small { color: var(--muted); font-size: 14px; }
  .more { display: block; margin: 12px auto; }
</style>
