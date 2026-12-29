<script lang="ts">
  // The picture of a thing of the game, from the user's own client; without it, one of ours.
  import Icon from '../lib/Icon.svelte';
  import { files, place } from './game.svelte.ts';

  let { icon, or, size = 44 }: { icon: string | null | undefined; or: string; size?: number } = $props();
  // None of them is there: not asked for one by one; they show by themselves once they are.
  const none = $derived(files.versions?.find((one) => one.version === place.version)?.no_icons);
  const from = $derived(icon && !none ? `/game/${place.version}/icons/${icon}.png` : '');
  let missing = $state('');
</script>

<span class="pic" style:width="{size}px" style:height="{size}px">
  {#if from && missing !== from}<img src={from} alt="" width={size} height={size} loading="lazy" onerror={() => (missing = from)} />
  {:else}<Icon of={or} size={Math.round(size * 0.55)} />{/if}
</span>

<style>
  .pic { display: inline-grid; place-items: center; flex: none; overflow: hidden; border: 1px solid var(--line-strong); border-radius: 20%; background: color-mix(in srgb, var(--own, var(--accent)) 20%, var(--surface-dim)); color: var(--own, var(--accent)); }
  img { display: block; object-fit: cover; }
</style>
