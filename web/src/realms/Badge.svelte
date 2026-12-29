<script lang="ts">
  // A player in one line: its level on the color of its class, its name, what it is.
  import type { Names } from './atlas.svelte.ts';
  import { class_colors } from './people.svelte.ts';
  import type { Player } from './types.ts';

  let { one, names, where = '', large = false }: { one: Pick<Player, 'name' | 'level' | 'race' | 'class'>; names: Names; where?: string; large?: boolean } = $props();
</script>

<span class={['who', { large }]} style:--class={class_colors[one.class] ?? '#a8a2b6'}>
  <span class="level">{one.level}</span>
  <span class="text"><b>{one.name}</b><small>{where || names.what(one)}</small></span>
</span>

<style>
  .who { display: flex; align-items: center; gap: 11px; min-width: 0; text-align: left; }
  .level { flex: none; width: 38px; height: 38px; border-radius: 11px; display: grid; place-items: center; font-weight: 700; color: #17171b; background: var(--class); box-shadow: inset 0 0 0 1px rgb(0 0 0 / 0.25); }
  .text { min-width: 0; }
  b, small { display: block; line-height: 1.25; overflow-wrap: anywhere; }
  small { color: var(--muted); font-size: 14px; font-weight: 400; }
  .large .level { width: 52px; height: 52px; border-radius: 14px; font-size: 20px; }
  .large b { font-size: 21px; }
  .large small { font-size: 15px; }
</style>
