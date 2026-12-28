<script lang="ts">
  import { Refused } from './api.ts';
  import { has, t } from './i18n.svelte.ts';
  import { changePassword } from './server.svelte.ts';

  let { onclose }: { onclose: (changed: boolean) => void } = $props();

  let dialog = $state<HTMLDialogElement>();
  let current = $state('');
  let wanted = $state('');
  let again = $state('');
  let error = $state('');
  let busy = $state(false);

  $effect(() => dialog?.showModal());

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
      onclose(true);
    } catch (failure) {
      const code = failure instanceof Refused ? failure.code : 'page';
      const key = `error.${code}`;
      error = has(key) ? t(key) : t('error.other', { code });
    } finally {
      busy = false;
    }
  }
</script>

<dialog bind:this={dialog} aria-labelledby="password-title" onclose={() => onclose(false)}>
  <form onsubmit={save}>
    <h2 id="password-title">{t('password.title')}</h2>
    <label>{t('password.current')}<input type="password" bind:value={current} autocomplete="current-password" required /></label>
    <label>{t('password.new')}<input type="password" bind:value={wanted} autocomplete="new-password" minlength="8" maxlength="128" required /></label>
    <label>{t('password.again')}<input type="password" bind:value={again} autocomplete="new-password" required /></label>
    <p class="muted">{t('password.rule')}</p>
    {#if error}<p class="error" role="alert">{error}</p>{/if}
    <div class="actions">
      <button type="button" onclick={() => dialog?.close()}>{t('password.cancel')}</button>
      <button class="primary" type="submit" disabled={busy}>{t('password.save')}</button>
    </div>
  </form>
</dialog>

<style>
  dialog { border: 1px solid var(--line-strong); border-radius: 16px; background: var(--surface); color: var(--text); padding: 26px 28px; width: min(420px, calc(100vw - 32px)); box-shadow: var(--shadow); }
  dialog::backdrop { background: rgb(4 8 14 / 0.6); }
  h2 { margin: 0 0 4px; font-size: 20px; }
  form { display: grid; gap: 14px; }
  p { margin: 0; }
  .actions { display: flex; justify-content: flex-end; gap: 10px; margin-top: 4px; }
</style>
