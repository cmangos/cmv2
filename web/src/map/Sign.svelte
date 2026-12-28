<script lang="ts">
  // How a box is, by its shape as much as by its color. Drawn in an <svg>, 16 by 16 around (x, y).
  import type { Tone } from './model.ts';

  let { tone, x = 0, y = 0 }: { tone: Tone; x?: number; y?: number } = $props();
</script>

<g class="sign {tone}" transform="translate({x} {y})" aria-hidden="true">
  {#if tone === 'ok'}
    <circle r="8" class="fill" /><path d="M-3.6 .3L-1 2.9 3.8-2.6" class="ink" />
  {:else if tone === 'busy'}
    <circle r="7" class="edge" /><path d="M0-7A7 7 0 0 1 0 7Z" class="fill" />
  {:else if tone === 'off'}
    <rect x="-7.5" y="-7.5" width="15" height="15" rx="3" class="fill" /><path d="M-2.4-3V3M2.4-3V3" class="ink" />
  {:else if tone === 'warn'}
    <path d="M0-8.4L9 7.4H-9Z" class="fill" /><path d="M0-3V2M0 4.6V4.8" class="ink" />
  {:else if tone === 'bad'}
    <path d="M-3.6-8.6H3.6L8.6-3.6V3.6L3.6 8.6H-3.6L-8.6 3.6V-3.6Z" class="fill" /><path d="M-3-3L3 3M3-3L-3 3" class="ink" />
  {:else}
    <path d="M0-8.5L8.5 0 0 8.5-8.5 0Z" class="edge" /><path d="M-1.9-1.6C-1.9-4 1.9-4 1.9-1.6 1.9-.2 0-.2 0 1.4M0 3.8V4" class="edge" />
  {/if}
</g>

<style>
  .fill { fill: var(--tone); }
  .edge { fill: none; stroke: var(--tone); stroke-width: 1.8; stroke-linecap: round; stroke-linejoin: round; }
  .ink { fill: none; stroke: var(--on-tone); stroke-width: 2.1; stroke-linecap: round; stroke-linejoin: round; }
</style>
