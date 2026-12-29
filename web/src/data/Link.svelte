<script lang="ts">
  // To another thing of the game.
  import type { Snippet } from 'svelte';
  import { href, type Tab } from './game.svelte.ts';
  import Pic from './Pic.svelte';

  let { to, id, icon, or = to, on = false, title, children }: { to: Tab; id: number; icon?: string | null; or?: string; on?: boolean; title?: string; children: Snippet } = $props();
</script>

<a class={['link', { on, bare: icon === undefined }]} href={href(to, id)} {title} aria-current={on ? 'true' : undefined}>
  {#if icon !== undefined}<Pic {icon} {or} size={30} />{/if}{@render children()}
</a>

<style>
  .link { display: inline-flex; align-items: center; gap: 9px; padding: 4px 13px 4px 5px; border: 1px solid var(--line); border-radius: 10px; background: var(--surface-hover); color: inherit; text-decoration: none; font-weight: 600; font-size: 15px; }
  .bare { padding: 5px 13px; }
  .link:hover, .on { border-color: var(--accent); }
  .link:focus-visible { outline: 2px solid var(--focus); outline-offset: 2px; }
</style>
