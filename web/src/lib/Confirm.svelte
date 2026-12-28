<script lang="ts">
  // Asked before what players would notice. Escape, or the first button, changes nothing.
  import { t } from './i18n.svelte.ts';

  let { title, text, action, red = false, onanswer }: { title: string; text: string; action: string; red?: boolean; onanswer: (yes: boolean) => void } = $props();
  let dialog = $state<HTMLDialogElement>();
  let yes = false;
  $effect(() => dialog?.showModal());
  function accept() {
    yes = true;
    dialog?.close();
  }
</script>

<dialog bind:this={dialog} aria-labelledby="confirm-title" aria-describedby="confirm-text" onclose={() => onanswer(yes)}>
  <h2 id="confirm-title">{title}</h2>
  <p id="confirm-text">{text}</p>
  <div class="actions">
    <!-- svelte-ignore a11y_autofocus -->
    <button type="button" autofocus onclick={() => dialog?.close()}>{t('password.cancel')}</button>
    <button type="button" class={red ? 'danger' : 'primary'} onclick={accept}>{action}</button>
  </div>
</dialog>
