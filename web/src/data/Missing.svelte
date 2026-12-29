<script lang="ts">
  // The files of cm_extract are not there: what it changes, and what to type. Nothing here runs it.
  import Icon from '../lib/Icon.svelte';
  import { t } from '../lib/i18n.svelte.ts';

  let { version, command, why }: { version: string; command: string; why?: string } = $props();
  const line = $derived(command.replace(/<[^>]*>/, `<${t('data.client', { version })}>`));
  let copied = $state(false);
  // Without HTTPS, a browser gives no clipboard but to the machine itself: selected, then.
  let text = $state<HTMLElement>();
  async function copy() {
    try {
      await navigator.clipboard.writeText(line);
      copied = true;
      setTimeout(() => (copied = false), 2000);
    } catch {
      const range = document.createRange();
      if (text) range.selectNodeContents(text);
      getSelection()?.removeAllRanges();
      getSelection()?.addRange(range);
    }
  }
</script>

<div class="command"><code bind:this={text}>{line}</code><button onclick={copy}><Icon of="copy" size={17} />{t(copied ? 'data.copied' : 'data.copy')}</button></div>
{#if why}<details><summary>{t('data.why')}</summary><p class="mono">{why}</p></details>{/if}

<style>
  .command { display: flex; align-items: center; gap: 12px; margin: 10px 0; padding: 10px 14px; border: 1px solid var(--line-strong); border-radius: 10px; background: var(--surface-dim); }
  code { flex: 1; min-width: 0; font: 15px/1.5 var(--mono); overflow-wrap: anywhere; }
  button { display: inline-flex; align-items: center; gap: 8px; flex: none; }
  details { color: var(--muted); font-size: 14px; }
  summary { cursor: pointer; }
  details p { margin: 6px 0 0; font-size: 13.5px; overflow-wrap: anywhere; }
</style>
