<script lang="ts">
  // What this sheet will show once there is a world database: said, never made up.
  import Icon from '../lib/Icon.svelte';
  import { t, type Key } from '../lib/i18n.svelte.ts';

  let { what }: { what: string[] } = $props();
</script>

<div class="wait">
  <h3><Icon of="data" size={18} />{t('data.world')}</h3>
  <p>{t('data.world.text')}</p>
  <ul>{#each what as one (one)}<li>{t(`data.world.${one}` as Key)}</li>{/each}</ul>
</div>

<style>
  .wait { margin-top: 22px; padding: 15px 17px; border: 1.5px dashed var(--line-strong); border-radius: 14px; color: var(--muted); }
  h3 { display: flex; align-items: center; gap: 9px; margin: 0 0 4px; font-size: 16px; color: var(--text); }
  p { margin: 0; }
  ul { display: flex; flex-wrap: wrap; gap: 8px; list-style: none; margin: 12px 0 0; padding: 0; }
  li { border: 1px solid var(--line); border-radius: 8px; padding: 3px 11px; font-size: 14.5px; }
</style>
