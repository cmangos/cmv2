<script lang="ts">
  // The things of a kind, in one version of the game: found on the left, looked at on the right. Made anew for another kind or
  // another version (the pictures are of one version).
  import { untrack } from 'svelte';
  import { Refused } from '../lib/api.ts';
  import { count } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { language, t, type Key } from '../lib/i18n.svelte.ts';
  import { whyNot } from '../lib/orders.svelte.ts';
  import CreatureSheet from './CreatureSheet.svelte';
  import FactionSheet from './FactionSheet.svelte';
  import { askList, askOne, filters, href, lookAtFiles, place, typed, type Creature, type Faction, type Item, type Kind, type Row, type Spell, type Zone } from './game.svelte.ts';
  import ItemSheet from './ItemSheet.svelte';
  import Pic from './Pic.svelte';
  import SpellSheet from './SpellSheet.svelte';
  import { detailOf, nameOf } from './words.ts';
  import ZoneSheet from './ZoneSheet.svelte';

  let { kind: given, number, live }: { kind: Kind; number: string; live: boolean } = $props();
  const kind = untrack(() => given);
  const version = untrack(() => place.version);

  // What was typed is kept from one version to another, not from one kind to another.
  let text = $state(typed.kind === kind ? typed.text : '');
  let only = $state(typed.kind === kind ? typed.only : '');
  $effect(() => {
    Object.assign(typed, { kind, text, only });
  });
  let rows = $state<Row[] | null>(null);
  let total = $state(0);
  let error = $state('');
  let sheet = $state.raw<unknown>(null);
  let gone = $state(0); // the number asked for that this version has not got
  let turn = 0;
  let last = 0;

  function failed(failure: unknown) {
    error = whyNot(failure);
    if (failure instanceof Refused && failure.code === 'no_data') void lookAtFiles().catch(() => {});
  }
  async function look(more = false) {
    const mine = ++turn;
    try {
      const got = await askList(version, kind, text.trim(), only, more ? (rows?.length ?? 0) : 0);
      if (mine !== turn) return;
      rows = more ? [...(rows ?? []), ...got.rows] : got.rows;
      total = got.total;
      error = '';
    } catch (failure) {
      if (mine === turn) failed(failure);
    }
  }
  $effect(() => {
    void [language.code, text, only];
    if (!live) return;
    const timer = setTimeout(() => void look(), 150);
    return () => clearTimeout(timer);
  });
  $effect(() => {
    void language.code;
    const [id, mine] = [place.id, ++last];
    if (!live) return;
    if (!id) {
      sheet = null;
      gone = 0;
      return;
    }
    askOne<unknown>(version, kind, id).then((got) => {
      if (mine !== last) return;
      gone = got === null ? id : 0;
      sheet = got;
      error = '';
    }, (failure) => {
      if (mine === last) failed(failure);
    });
  });
</script>

{#if error}<div class="banner bad" role="alert"><p>{error}</p></div>{/if}
<div class="duo {kind}">
  <div class="found">
    <label class="search"><Icon of="search" size={19} /><input type="search" bind:value={text} maxlength="64" placeholder={t(kind === 'items' ? 'data.search.items' : 'data.search')} aria-label={t('data.search')} spellcheck="false" autocomplete="off" /></label>
    <div class="chips" role="radiogroup" aria-label={t('player.show')}>
      {#each ['', ...filters[kind]] as one (one)}<button class="chip" role="radio" aria-checked={only === one} onclick={() => (only = one)}>{t((one ? `data.only.${one}` : 'player.filter.all') as Key)}</button>{/each}
      {#if rows}<span class="muted">{count(total)}</span>{/if}
    </div>
    <div class="panel rows">
      {#each rows ?? [] as row (row.id)}
        <a class="row" href={href(kind, row.id)} aria-current={place.id === row.id ? 'true' : undefined}>
          <Pic icon={row.icon} or={row.race ? 'account' : kind} />
          <span><b>{nameOf(kind, row)}</b><small>{detailOf(kind, row)}</small></span><em>{row.id}</em>
        </a>
      {:else}<p class="splash">{t(rows ? 'data.nothing' : 'data.wait')}</p>{/each}
      {#if rows && rows.length < total}<button class="more" onclick={() => look(true)}>{t('do.more')}</button>{/if}
    </div>
  </div>
  <div class="panel one">
    {#if gone}<p class="splash">{t('data.gone', { id: gone, version: number })}</p>
    {:else if !sheet}<p class="splash">{t('data.choose')}</p>
    {:else if kind === 'spells'}<SpellSheet spell={sheet as Spell} />
    {:else if kind === 'items'}<ItemSheet item={sheet as Item} />
    {:else if kind === 'creatures'}<CreatureSheet creature={sheet as Creature} />
    {:else if kind === 'zones'}{#key (sheet as Zone).id}<ZoneSheet zone={sheet as Zone} />{/key}
    {:else}<FactionSheet faction={sheet as Faction} />{/if}
  </div>
</div>

<style>
  .duo { display: grid; grid-template-columns: minmax(300px, 520px) minmax(0, 1fr); gap: 16px; align-items: start; }
  .found { display: grid; gap: 12px; }
  .search { max-width: none; }
  .rows { padding: 0; overflow: hidden; }
  .row { display: grid; grid-template-columns: 44px minmax(0, 1fr) auto; gap: 12px; align-items: center; padding: 8px 14px; border-top: 1px solid var(--line); color: inherit; text-decoration: none; }
  .row:first-child { border-top: 0; }
  .row:hover { background: var(--surface-hover); }
  .row[aria-current] { background: color-mix(in srgb, var(--accent) 24%, var(--surface)); }
  .row b { display: block; line-height: 1.25; overflow-wrap: anywhere; }
  .row small { display: block; color: var(--muted); font-size: 14px; overflow-wrap: anywhere; }
  .row em { font-style: normal; font-size: 14px; color: var(--muted); }
  .more { display: block; margin: 12px auto; }
  .one { position: sticky; top: 16px; }
  .row:focus-visible { outline: 2px solid var(--focus); outline-offset: -2px; }
  @media (max-width: 1500px) { .duo { grid-template-columns: minmax(280px, 380px) minmax(0, 1fr); } }
  @media (max-width: 800px) { .duo { grid-template-columns: minmax(0, 1fr); } .one { position: static; order: -1; } }
</style>
