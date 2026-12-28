<script lang="ts">
  // How a thing is: its shape, its color, its word.
  import { t, type Key } from '../lib/i18n.svelte.ts';
  import type { Tone } from './model.ts';
  import Sign from './Sign.svelte';

  let { tone, state }: { tone: Tone; state: string } = $props();
</script>

<span class="how {tone}"><svg viewBox="-10 -10 20 20" width="16" height="16"><Sign {tone} /></svg>{t(state as Key)}</span>

<style>
  .how { display: inline-flex; align-items: center; gap: 6px; font-size: 14px; font-weight: 650; color: var(--tone); white-space: nowrap; flex: none; }
</style>
