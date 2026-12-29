<script lang="ts">
  // What can be asked of a service: start, start again, stop.
  import Confirm from '../lib/Confirm.svelte';
  import Icon from '../lib/Icon.svelte';
  import { t, type Key } from '../lib/i18n.svelte.ts';
  import { order } from '../lib/orders.svelte.ts';
  import type { Box } from './model.ts';

  let { box, live }: { box: Box; live: boolean } = $props();

  type Verb = 'start' | 'restart' | 'stop';
  let asked = $state<{ verb: Verb; id: string } | null>(null);
  let busy = $state(false);

  const now = $derived(box.state.replace('state.', ''));
  const is_down = $derived(box.service?.held || box.service?.given_up || now === 'stopped');
  const moves = $derived(['launching', 'loading', 'stopping'].includes(now));
  // The store never stops alone: the others need it. And this page could not start itself again.
  const verbs = $derived<Verb[]>(is_down ? ['start'] : ['login', 'social', 'relay', 'map'].includes(box.id) ? ['restart', 'stop'] : ['restart']);
  const icons = { start: 'start', restart: 'restart', stop: 'stop' };

  async function send(verb: Verb, id: string) {
    busy = true;
    await order(`service.${verb}`, { service: id }, `order.${verb}`, { name: t(`node.${id}` as Key) });
    busy = false;
  }
</script>

<div class="acts">
  {#each verbs as verb (verb)}
    <button class={{ primary: verb === 'start' }} disabled={!live || busy || (moves && verb !== 'stop')} onclick={() => (verb === 'start' ? send(verb, box.id) : (asked = { verb, id: box.id }))}>
      <Icon of={icons[verb]} size={17} />{t(`do.${verb}`)}
    </button>
  {/each}
</div>

{#if asked}
  {const verb = $derived(asked.verb)}
  {const id = $derived(asked.id)}
  <Confirm
    title={t(verb === 'stop' ? 'ask.stop' : 'ask.restart', { name: t(`node.${id}` as Key) })}
    text={t(`ask.${verb}.${id}` as Key)}
    action={t(`do.${verb}`)}
    red={verb === 'stop'}
    onanswer={(yes) => {
      const [what, whom] = [verb, id];
      asked = null;
      if (yes) void send(what, whom);
    }}
  />
{/if}
