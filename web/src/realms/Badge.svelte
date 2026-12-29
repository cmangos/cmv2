<script lang="ts">
  // A player in one line: its face and its level, its name, what it is. Without the pictures of the client, its level alone, on the
  // color of its class.
  import { files } from '../data/game.svelte.ts';
  import type { Names } from './atlas.svelte.ts';
  import { class_colors } from './people.svelte.ts';
  import type { Player } from './types.ts';

  let { one, names, where = '', large = false }: { one: Pick<Player, 'name' | 'level' | 'race' | 'class' | 'gender'>; names: Names; where?: string; large?: boolean } = $props();
  // None is there: not asked for one by one.
  const none = $derived(files.versions?.find((known) => known.version === names.version)?.no_icons);
  const face = $derived(none ? '' : `/game/${names.version}/icons/player_race_${one.race}_${one.gender}.png`);
  const craft = $derived(none ? '' : `/game/${names.version}/icons/player_class_${one.class}.png`);
  let missing = $state<string[]>([]);
  const lost = (from: string) => () => (missing = [...missing, from]);
</script>

<span class={['who', { large }]} style:--class={class_colors[one.class] ?? '#a8a2b6'}>
  {#if face && !missing.includes(face)}<span class="face"><img src={face} alt="" onerror={lost(face)} /><em>{one.level}</em></span>
  {:else}<span class="level">{one.level}</span>{/if}
  <span class="text"><b>{one.name}</b><small>{#if !where && craft && !missing.includes(craft)}<img src={craft} alt="" onerror={lost(craft)} />{/if}{where || names.what(one)}</small></span>
</span>

<style>
  .who { display: flex; align-items: center; gap: 12px; min-width: 0; text-align: left; --side: 44px; }
  .level, .face { flex: none; width: var(--side); height: var(--side); border-radius: 11px; }
  .level { display: grid; place-items: center; font-weight: 700; color: #17171b; background: var(--class); box-shadow: inset 0 0 0 1px rgb(0 0 0 / 0.25); }
  .face { position: relative; border: 2px solid var(--class); }
  .face img { display: block; width: 100%; height: 100%; border-radius: 9px; object-fit: cover; }
  .face em { position: absolute; right: -7px; bottom: -6px; min-width: 21px; padding: 0 4px; border-radius: 7px; font-size: 12.5px; line-height: 18px; font-style: normal; font-weight: 700; text-align: center; color: #17171b; background: var(--class); box-shadow: 0 0 0 2px var(--surface); }
  .text { min-width: 0; }
  b, small { display: block; line-height: 1.25; overflow-wrap: anywhere; }
  small { color: var(--muted); font-size: 14px; font-weight: 400; }
  small img { width: 18px; height: 18px; margin-right: 6px; border-radius: 4px; vertical-align: -4px; }
  .large { --side: 60px; }
  .large .level { border-radius: 14px; font-size: 20px; }
  .large b { font-size: 21px; }
  .large small { font-size: 15px; }
</style>
