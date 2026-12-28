<script lang="ts">
  // The language and the colors.
  import { language, languages, setLanguage, t, type Language } from './i18n.svelte.ts';
  import { setTheme, theme, themes, type Theme } from './theme.svelte.ts';
</script>

<div class="choices">
  <select aria-label={t('app.language')} title={t('app.language')} value={language.wanted} onchange={(event) => setLanguage(event.currentTarget.value as Language | 'auto')}>
    <option value="auto">{t('language.auto')}</option>
    {#each languages as one (one.code)}<option value={one.code}>{one.name}</option>{/each}
  </select>
  <select aria-label={t('app.theme')} title={t('app.theme')} value={theme.value} onchange={(event) => setTheme(event.currentTarget.value as Theme)}>
    {#each themes as one (one)}<option value={one}>{t(`theme.${one}`)}</option>{/each}
  </select>
</div>

<style>
  .choices { display: flex; gap: 8px; }
</style>
