<script lang="ts">
  // The game as the client has it: looked for, looked at, never changed here.
  import { count } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { t } from '../lib/i18n.svelte.ts';
  import { whyNot } from '../lib/orders.svelte.ts';
  import { chooseVersion, files, href, lookAtFiles, place, tabs, versions, type Kind } from './game.svelte.ts';
  import Missing from './Missing.svelte';
  import Talents from './Talents.svelte';
  import Things from './Things.svelte';

  let { live }: { live: boolean } = $props();

  const numbers = Object.fromEntries(versions) as Record<string, string>;
  const here = $derived(files.versions?.find((one) => one.version === place.version));
  const kind = $derived(place.tab === 'talents' ? null : (place.tab as Kind));
  let error = $state('');

  // What lacks may come at any time: cm_extract is run beside.
  $effect(() => {
    if (!live) return;
    const look = () => lookAtFiles().then(() => (error = ''), (failure) => (error = whyNot(failure)));
    void look();
    const timer = setInterval(() => {
      if (!files.versions || files.versions.some((one) => !one.counts || one.no_icons || one.no_maps)) void look();
    }, 5000);
    return () => clearInterval(timer);
  });
</script>

<div class={['data', { stale: !live }]}>
  <div class="tools">
    <div class="versions" role="radiogroup" aria-label={t('realm.version')}>
      {#each versions as [key, number] (key)}<button class="chip" role="radio" aria-checked={place.version === key} onclick={() => chooseVersion(key)}>{number}</button>{/each}
    </div>
    <span class="muted">{t('data.from_client')}</span>
  </div>
  {#if error}<div class="banner bad" role="alert"><p>{error}</p></div>{/if}
  {#if !here}<p class="splash">{t('data.wait')}</p>
  {:else if !here.counts}
    <div class="panel nothing">
      <h2>{t('data.missing', { version: numbers[place.version]! })}</h2>
      <p>{t('data.missing.text')}</p>
      <p class="muted">{t('data.missing.do')}</p>
      <Missing version={numbers[place.version]!} command={here.command ?? ''} why={here.why} />
    </div>
  {:else}
    {#each [['data.no_icons', here.no_icons], ['data.no_maps', here.no_maps]] as const as [what, command] (what)}
      {#if command && (what === 'data.no_icons' ? place.tab !== 'zones' : place.tab === 'zones')}<div class="panel lack"><p>{t(what)}</p><Missing version={numbers[place.version]!} {command} /></div>{/if}
    {/each}
    <nav class="tabs" aria-label={t('nav.data')}>
      {#each tabs as one (one)}
        <a class="tab {one}" href={href(one)} aria-current={place.tab === one ? 'page' : undefined}><span class="tile"><Icon of={one} /></span><span><b>{t(`data.${one}`)}</b>{here.counts[one] ? count(here.counts[one]) : '–'}</span></a>
      {/each}
    </nav>
    {#if !kind}{#key place.version}<Talents />{/key}
    {:else if here.counts[kind] === 0}<div class="panel nothing"><p>{t('data.no_list', { version: numbers[place.version]! })}</p></div>
    {:else}
      {#key `${place.version}/${kind}`}<Things {kind} {live} number={numbers[place.version]!} />{/key}
    {/if}
  {/if}
</div>

<style>
  .data { display: grid; gap: 14px; }
  .stale { filter: saturate(0.15); opacity: 0.6; }
  .versions { display: inline-flex; gap: 8px; }
  .nothing { max-width: 900px; }
  .nothing h2 { font-size: 22px; }
  .nothing p { margin: 0 0 8px; }
  .lack p { margin: 0; }
  .tabs { display: grid; grid-template-columns: repeat(6, minmax(0, 1fr)); gap: 12px; }
  .tab { display: flex; align-items: center; gap: 12px; padding: 12px 14px; border: 1.5px solid transparent; border-radius: 14px; background: var(--surface); color: var(--muted); font-size: 14px; text-decoration: none; }
  .tab b { display: block; font-size: 17px; line-height: 1.2; color: var(--text); }
  .tab .tile { width: 40px; height: 40px; }
  .tab:hover { background: var(--surface-hover); }
  .tab[aria-current] { border-color: var(--own); background: color-mix(in srgb, var(--own) 13%, var(--surface)); }
  .tab:focus-visible { outline: 2px solid var(--focus); outline-offset: -2px; }
  @media (max-width: 1500px) { .tabs { grid-template-columns: repeat(3, minmax(0, 1fr)); } }
  @media (max-width: 800px) { .tabs { grid-template-columns: 1fr 1fr; gap: 8px; } }
</style>
