<script lang="ts">
  // What is one's own: the language, the colors, the menu, the password. All but the password stays in this browser.
  import Icon from './Icon.svelte';
  import { language, languages, setLanguage, t } from './i18n.svelte.ts';
  import Pick from './Pick.svelte';
  import { setTheme, theme, themes } from './theme.svelte.ts';

  let { narrow, onfold, onpassword }: { narrow: boolean; onfold: (narrow: boolean) => void; onpassword: () => void } = $props();

  const spoken = ['auto', ...languages.map((one) => one.code)] as const;
  const menus = ['wide', 'narrow'] as const;
</script>

<div class="panel">
  <section>
    <div><h2>{t('app.language')}</h2><p>{t('prefs.language')}</p></div>
    <Pick label={t('app.language')} values={spoken} name={(one) => languages.find((known) => known.code === one)?.name ?? t('prefs.auto')} bind:value={() => language.wanted, setLanguage} />
  </section>
  <section>
    <div><h2>{t('app.theme')}</h2><p>{t('prefs.theme')}</p></div>
    <Pick label={t('app.theme')} values={themes} name={(one) => t(one === 'auto' ? 'prefs.auto' : `theme.${one}`)} bind:value={() => theme.value, setTheme} />
  </section>
  <section>
    <div><h2>{t('nav.label')}</h2><p>{t('prefs.menu')}</p></div>
    <Pick label={t('nav.label')} values={menus} name={(one) => t(`prefs.menu.${one}`)} bind:value={() => (narrow ? 'narrow' : 'wide'), (one) => onfold(one === 'narrow')} />
  </section>
  <section>
    <div><h2>{t('login.password')}</h2><p>{t('prefs.password')}</p></div>
    <div class="acts"><button onclick={onpassword}><Icon of="password" size={18} />{t('account.password')}</button></div>
  </section>
</div>

<style>
  .panel { max-width: 860px; padding-block: 6px; }
  section { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: 12px 24px; padding: 18px 0; }
  section + section { border-top: 1px solid var(--line); }
  h2 { margin: 0; font-size: 17px; line-height: 1.3; }
  p { margin: 2px 0 0; color: var(--muted); font-size: 15px; }
</style>
