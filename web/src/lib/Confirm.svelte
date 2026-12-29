<script lang="ts">
  // Asked before what players would notice. Escape, or the first button, changes nothing.
  import { t } from './i18n.svelte.ts';

  // With a `word`: it has to be typed first, for what cannot be undone.
  let { title, text, action, red = false, word = '', onanswer }: { title: string; text: string; action: string; red?: boolean; word?: string; onanswer: (yes: boolean) => void } = $props();
  let typed = $state('');
  const agreed = $derived(!word || typed.trim().toUpperCase() === word.toUpperCase());
  let dialog = $state<HTMLDialogElement>();
  let yes = false;
  $effect(() => dialog?.showModal());
  function accept(event: SubmitEvent) {
    event.preventDefault();
    if (!agreed) return;
    yes = true;
    dialog?.close();
  }
</script>

<dialog bind:this={dialog} aria-labelledby="confirm-title" aria-describedby="confirm-text" onclose={() => onanswer(yes)}>
  <form onsubmit={accept}>
    <h2 id="confirm-title">{title}</h2>
    <p id="confirm-text">{text}</p>
    <!-- svelte-ignore a11y_autofocus -->
    {#if word}<label class="word">{t('confirm.type', { word })}<input autofocus bind:value={typed} maxlength="64" spellcheck="false" autocomplete="off" autocapitalize="characters" /></label>{/if}
    <div class="actions">
      <!-- svelte-ignore a11y_autofocus -->
      <button type="button" autofocus={!word} onclick={() => dialog?.close()}>{t('password.cancel')}</button>
      <button type="submit" class={red ? 'danger' : 'primary'} disabled={!agreed}>{action}</button>
    </div>
  </form>
</dialog>

<style>
  form { display: grid; gap: 14px; }
</style>
