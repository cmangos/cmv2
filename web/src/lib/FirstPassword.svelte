<script lang="ts">
  import { Refused } from './api.ts';
  import Choices from './Choices.svelte';
  import { has, t } from './i18n.svelte.ts';
  import { changePassword, logout } from './server.svelte.ts';

  let current = $state('');
  let wanted = $state('');
  let again = $state('');
  let error = $state('');
  let busy = $state(false);

  async function save(event: SubmitEvent) {
    event.preventDefault();
    if (busy) return;
    error = '';
    if (wanted !== again) {
      error = t('password.differ');
      return;
    }
    busy = true;
    try {
      await changePassword(current, wanted);
    } catch (failure) {
      const code = failure instanceof Refused ? failure.code : 'page';
      const key = `error.${code}`;
      error = has(key) ? t(key) : t('error.other', { code });
    } finally {
      busy = false;
    }
  }
</script>

<main>
  <form onsubmit={save}>
    <h1><img src="/icon.svg" alt="" width="56" height="56" /> <span>CMaNGOSv2<small>{t('app.brand')}</small></span></h1>
    <p class="banner warn">{t('first.text')}</p>
    <!-- svelte-ignore a11y_autofocus -->
    <label>{t('password.current')}<input type="password" bind:value={current} autocomplete="current-password" autofocus required /></label>
    <label>{t('password.new')}<input type="password" bind:value={wanted} autocomplete="new-password" minlength="8" maxlength="128" required /></label>
    <label>{t('password.again')}<input type="password" bind:value={again} autocomplete="new-password" required /></label>
    <p class="muted">{t('password.rule')}</p>
    {#if error}<p class="error" role="alert">{error}</p>{/if}
    <button class="primary" type="submit" disabled={busy}>{t('password.save')}</button>
    <button type="button" onclick={logout}>{t('account.logout')}</button>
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
