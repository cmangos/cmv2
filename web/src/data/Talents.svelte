<script lang="ts">
  // The three trees of a class; the talent chosen beside them, one rank at a time. The class is in the address, as an id elsewhere.
  import { whyNot } from '../lib/orders.svelte.ts';
  import { language, t } from '../lib/i18n.svelte.ts';
  import { askOne, askTalents, href, place, type Spell, type Talent, type Talents } from './game.svelte.ts';
  import Pic from './Pic.svelte';
  import SpellSheet from './SpellSheet.svelte';

  const colors: Record<number, string> = { 1: '#c79c6e', 2: '#f58cba', 3: '#abd473', 4: '#fff569', 5: '#ffffff', 6: '#e0405a', 7: '#2f7bff', 8: '#69ccf0', 9: '#9482c9', 11: '#ff7d0a' };
  const trees = ['spells', 'items', 'zones'];

  let shown = $state<Talents | null>(null);
  let error = $state('');
  let talent = $state<Talent | null>(null);
  let rank = $state(0);
  let spell = $state<Spell | null>(null);
  let turn = 0;

  $effect(() => {
    void language.code;
    const [version, wanted, mine] = [place.version, place.id, ++turn];
    askTalents(version, wanted).then((got) => {
      if (mine !== turn) return;
      shown = got;
      error = '';
      choose(got.trees[0]?.talents[0] ?? null);
    }, (failure) => {
      if (mine === turn) error = whyNot(failure);
    });
  });
  let last = 0;
  function choose(one: Talent | null, which = 0) {
    talent = one;
    rank = which;
    const mine = ++last;
    const id = one?.ranks[which];
    if (!id) {
      spell = null;
      return;
    }
    askOne<Spell>(place.version, 'spells', id).then((got) => {
      if (mine === last) spell = got;
    }, (failure) => {
      if (mine === last) error = whyNot(failure);
    });
  }
  const all = $derived(new Map(shown?.trees.flatMap((tree) => tree.talents.map((one) => [one.id, one] as const))));
</script>

{#if error}<div class="banner bad" role="alert"><p>{error}</p></div>{/if}
{#if shown}
  <div class="chips">
    {#each shown.classes as one (one.id)}<a class="chip" href={href('talents', one.id)} aria-current={shown.class === one.id ? 'true' : undefined}><i style:background={colors[one.id] ?? 'var(--accent)'}></i>{one.name}</a>{/each}
  </div>
  <div class="duo">
    <div class="trees">
      {#each shown.trees as tree, i (tree.id)}
        <section class="tree {trees[i % 3]}">
          <h2><Pic icon={tree.icon} or="talents" size={34} />{tree.name}</h2>
          <div class="grid">
            {#each tree.talents as one (one.id)}
              <button class={['talent', { on: talent?.id === one.id }]} style:grid-row={one.row + 1} style:grid-column={one.column + 1} aria-pressed={talent?.id === one.id}
                aria-label={t('data.talent.ranks', { name: one.name, count: one.ranks.length })} title={one.needs ? t('data.talent.needs', { name: all.get(one.needs.id)?.name ?? '' }) : one.name} onclick={() => choose(one)}>
                <Pic icon={one.icon} or="talents" size={46} /><small>{one.ranks.length}</small>
              </button>
            {/each}
          </div>
        </section>
      {/each}
    </div>
    <div class="panel side">
      {#if talent}
        {#if talent.ranks.length > 1}<div class="chips ranks" role="group" aria-label={t('data.ranks')}>{#each talent.ranks as id, i (id)}<button class="chip" aria-pressed={rank === i} onclick={() => choose(talent, i)}>{t('data.rank', { count: i + 1 })}</button>{/each}</div>{/if}
        {#if talent.needs}<p class="muted">{t('data.talent.needs', { name: all.get(talent.needs.id)?.name ?? '' })}</p>{/if}
        {#if spell}<SpellSheet {spell} />{/if}
      {/if}
    </div>
  </div>
{:else if !error}<p class="splash">{t('data.wait')}</p>{/if}

<style>
  .chips { margin-bottom: 14px; }
  .chip i { width: 11px; height: 11px; border-radius: 50%; border: 1px solid var(--line-strong); }
  .duo { display: grid; grid-template-columns: minmax(0, 1fr) minmax(340px, 440px); gap: 16px; align-items: start; }
  .trees { display: grid; grid-template-columns: repeat(3, minmax(0, 1fr)); gap: 16px; }
  .tree { padding: 16px; border-radius: 16px; background: linear-gradient(170deg, color-mix(in srgb, var(--own) 20%, var(--surface)), var(--surface) 60%); }
  .tree h2 { display: flex; align-items: center; gap: 10px; margin: 0 0 16px; font-size: 18px; }
  .grid { display: grid; grid-template-columns: repeat(4, 1fr); gap: 14px 6px; justify-items: center; }
  .talent { position: relative; padding: 0; border: 0; background: none; line-height: 0; border-radius: 10px; }
  .talent.on { outline: 3px solid var(--accent); outline-offset: 2px; }
  .talent small { position: absolute; right: -6px; bottom: -6px; min-width: 20px; padding: 0 4px; border: 1px solid var(--own); border-radius: 6px; background: var(--bg); font-size: 13px; font-weight: 700; line-height: 18px; text-align: center; }
  .side { position: sticky; top: 16px; max-height: calc(100vh - 32px); overflow: auto; }
  @media (max-width: 1350px) { .duo { grid-template-columns: minmax(0, 1fr); } .side { position: static; max-height: none; } }
  @media (max-width: 800px) { .trees { grid-template-columns: minmax(0, 1fr); } }
</style>
