<script lang="ts">
  import { Refused } from './api.ts';
  import Choices from './Choices.svelte';
  import { has, t } from './i18n.svelte.ts';
  import { login, server } from './server.svelte.ts';

  let name = $state('');
  let password = $state('');
  let error = $state('');
  let busy = $state(false);

  async function submit(event: SubmitEvent) {
    event.preventDefault();
    if (busy) return;
    busy = true;
    error = '';
    try {
      await login(name.trim(), password);
    } catch (failure) {
      const code = failure instanceof Refused ? failure.code : 'page';
      const key = `error.${code}`;
      error = has(key) ? t(key) : t('error.other', { code });
      password = '';
    } finally {
      busy = false;
    }
  }
</script>

<main>
  <form onsubmit={submit}>
    <h1><img src="/icon.svg" alt="" width="56" height="56" /> <span>CMaNGOSv2<small>{t('app.brand')}</small></span></h1>
    {#if server.over}<p class="banner">{t('login.over')}</p>{/if}
    {#if server.session.default_password}<p class="banner warn">{t('login.first')}</p>{/if}
    <!-- svelte-ignore a11y_autofocus -->
    <label>{t('login.name')}<input bind:value={name} autocomplete="username" autocapitalize="none" spellcheck="false" maxlength="32" autofocus required /></label>
    <label>{t('login.password')}<input type="password" bind:value={password} autocomplete="current-password" maxlength="128" required /></label>
    {#if error}<p class="error" role="alert">{error}</p>{/if}
    <button class="primary" type="submit" disabled={busy}>{busy ? t('login.busy') : t('login.submit')}</button>
    <p class="muted">{t('login.note')}</p>
  </form>
  <Choices />
</main>

<style>
  main { min-height: 100vh; display: grid; place-content: center; justify-items: center; gap: 22px; padding: 24px; }
  form { width: min(400px, calc(100vw - 32px)); display: grid; gap: 16px; background: var(--surface); border: 1px solid var(--line-strong); border-radius: 18px; padding: 30px 32px; box-shadow: var(--shadow); }
  h1 img { border-radius: 13px; }
  h1 { display: flex; align-items: center; gap: 13px; margin: 0 0 4px; font-size: 24px; line-height: 1.1; }
  small { display: block; font-size: 13.5px; font-weight: 450; color: var(--muted); margin-top: 3px; }
  p { margin: 0; }
  .muted { font-size: 13px; }
</style>
