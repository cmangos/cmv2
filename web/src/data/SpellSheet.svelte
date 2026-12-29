<script lang="ts">
  import { t } from '../lib/i18n.svelte.ts';
  import type { Spell } from './game.svelte.ts';
  import Link from './Link.svelte';
  import Pic from './Pic.svelte';
  import { auraName, costOf, effectName, nameOf, number, schoolNames, schoolsOf, targetName, time } from './words.ts';

  let { spell }: { spell: Spell } = $props();
  const amount = (min: number, max: number) => {
    const [low, high] = [Math.abs(min), Math.abs(max)].sort((a, b) => a - b) as [number, number];
    return low === high ? number(high) : t('data.between', { low: number(low), high: number(high) });
  };
</script>

<article class="sheet {schoolsOf(spell.school)[0]}">
  <header><Pic icon={spell.icon} or="spells" size={72} /><div><h2>{nameOf('spells', spell)}</h2><span>{[spell.rank, t('data.spell', { id: spell.id })].filter(Boolean).join(' · ')}</span></div></header>
  {#if spell.text}<p class="quote">{spell.text}</p>{/if}
  {#if spell.aura_text}<p class="quote aura"><b>{t('data.aura.text')}</b> {spell.aura_text}</p>{/if}
  <h3>{t('data.short')}</h3>
  <div class="facts">
    <div><b>{schoolNames(spell.school)}</b>{t('data.school')}</div>
    <div><b>{costOf(spell)}</b>{t('data.cost')}</div>
    <div><b>{spell.cast_ms > 0 ? time(spell.cast_ms) : t('data.instant')}</b>{t('data.cast')}</div>
    {#if spell.range > 0}<div><b>{spell.range >= 50000 ? t('data.anywhere') : t('data.meters', { count: number(spell.range) })}</b>{t('data.range')}</div>{/if}
    {#if spell.duration_ms !== 0}<div><b>{spell.duration_ms < 0 ? t('data.forever') : time(spell.duration_ms)}</b>{t('data.duration')}</div>{/if}
    <div><b>{spell.cooldown_ms ? time(spell.cooldown_ms) : t('data.none')}</b>{t('data.cooldown')}</div>
    {#if spell.level}<div><b>{spell.level}</b>{t('data.level')}</div>{/if}
    {#if spell.dispel}<div><b>{spell.dispel}</b>{t('data.dispel')}</div>{/if}
    {#if spell.mechanic}<div><b>{spell.mechanic}</b>{t('data.mechanic')}</div>{/if}
    {#if spell.stack > 1}<div><b>{spell.stack}</b>{t('data.stack')}</div>{/if}
    {#if spell.charges}<div><b>{spell.charges}</b>{t('data.charges')}</div>{/if}
    {#if spell.chance > 0 && spell.chance < 100}<div><b>{spell.chance} %</b>{t('data.chance')}</div>{/if}
    {#if spell.near}<div><b>{spell.near}</b>{t('data.near')}</div>{/if}
  </div>
  {#if spell.effects.length}
    <h3>{t('data.does')}</h3>
    {#each spell.effects as one, i (i)}
      <div class="effect"><i>{i + 1}</i>
        <div><b>{one.aura ? auraName(one.aura) : effectName(one.effect)}</b>
          <span>{[amount(one.min, one.max), one.period_ms ? t('data.every', { time: time(one.period_ms) }) : '', targetName(one.target), one.radius ? t('data.around', { count: number(one.radius) }) : '', one.jumps > 1 ? t('data.jumps', { count: one.jumps }) : ''].filter((text) => text && text !== '0').join(' · ')}</span></div>
        {#if one.item}<Link to="items" id={one.item.id} icon={one.item.icon}>{nameOf('items', one.item)}</Link>{/if}
        {#if one.spell}<Link to="spells" id={one.spell.id} icon={one.spell.icon}>{one.spell.name}</Link>{/if}
      </div>
    {/each}
  {/if}
  {#if spell.reagents.length || spell.tools.length}
    <h3>{t('data.reagents')}</h3>
    <div class="links">
      {#each spell.reagents as one (one.id)}<Link to="items" id={one.id} icon={one.icon}>{one.count} × {nameOf('items', one)}</Link>{/each}
      {#each spell.tools as one (one.id)}<Link to="items" id={one.id} icon={one.icon}>{t('data.tool', { name: nameOf('items', one) })}</Link>{/each}
    </div>
  {/if}
  {#if spell.ranks.length}
    <h3>{t('data.ranks')}</h3>
    <div class="links">{#each spell.ranks as one (one.id)}<Link to="spells" id={one.id} icon={one.icon} on={one.id === spell.id}>{one.rank}</Link>{/each}</div>
  {/if}
  {#if spell.skills.length || spell.talent}
    <h3>{t('data.from')}</h3>
    <div class="links">
      {#if spell.talent}<Link to="talents" id={spell.talent.class} icon={null}>{t('data.talent', { tree: spell.talent.tree, of: spell.talent.class_name })}</Link>{/if}
      {#each spell.skills as one (one.id)}<span class="plain"><Pic icon={one.icon} or="skill" size={30} />{one.rank > 1 ? t('data.skill.from', { name: one.name, rank: one.rank }) : one.name}</span>{/each}
    </div>
  {/if}
</article>

<style>
  .aura { font-size: 15px; }
  .effect { display: flex; flex-wrap: wrap; align-items: center; gap: 12px; margin-top: 8px; padding: 10px 14px; border-radius: 12px; background: var(--surface-hover); }
  .effect i { width: 28px; height: 28px; border-radius: 8px; display: grid; place-items: center; flex: none; font-style: normal; font-weight: 700; color: var(--accent); background: color-mix(in srgb, var(--accent) 24%, transparent); }
  .effect div { flex: 1; min-width: 160px; }
  .effect b { display: block; }
  .effect span { color: var(--muted); font-size: 15px; }
  .plain { display: inline-flex; align-items: center; gap: 9px; padding: 4px 13px 4px 5px; border-radius: 10px; background: var(--surface-hover); font-weight: 600; font-size: 15px; }
</style>
