<script lang="ts">
  import { onMount } from 'svelte';
  import Preferences from './lib/Preferences.svelte';
  import { clock, count, memory } from './lib/format.ts';
  import Confirm from './lib/Confirm.svelte';
  import Icon from './lib/Icon.svelte';
  import { t, type Key } from './lib/i18n.svelte.ts';
  import { keep, kept } from './lib/storage.ts';
  import FirstPassword from './lib/FirstPassword.svelte';
  import Login from './lib/Login.svelte';
  import Accounts from './accounts/Accounts.svelte';
  import Logs from './logs/Logs.svelte';
  import Data from './data/Data.svelte';
  import { order, said } from './lib/orders.svelte.ts';
  import PasswordDialog from './lib/PasswordDialog.svelte';
  import { logout, server, start } from './lib/server.svelte.ts';
  import BaseDetails from './map/BaseDetails.svelte';
  import Details from './map/Details.svelte';
  import Events from './map/Events.svelte';
  import Map from './map/Map.svelte';
  import { draw, idOf } from './map/model.ts';
  import Sign from './map/Sign.svelte';
  import Realms from './realms/Realms.svelte';
  import { place as among } from './accounts/place.svelte.ts';
  import { place } from './realms/place.svelte.ts';

  // The screen is in the address: back, a bookmark and a reload find it again.
  const screens = ['overview', 'realms', 'accounts', 'logs', 'data'] as const;
  type Screen = (typeof screens)[number];
  const asked = (): Screen | 'preferences' => ([...screens, 'preferences'] as const).find((one) => location.hash.slice(1).split('/')[0] === one) ?? 'overview';
  let screen = $state<Screen | 'preferences'>(asked());
  let making = $state(false); // a realm
  let registering = $state(false); // an account
  let paused = $state(false); // the logs
  let stopping = $state(false); // asked: the whole server

  let selected = $state('store');
  let changing = $state(false);
  let narrow = $state(kept('menu') === 'narrow'); // the menu: its pictures only
  function fold(to: boolean) {
    narrow = to;
    keep('menu', narrow ? 'narrow' : 'wide');
  }
  let changed = $state(false);

  onMount(() => void start());
  $effect(() => {
    document.title = t('app.title');
  });
  $effect(() => {
    if (server.user !== 'in') {
      selected = 'store';
      changing = false;
      changed = false;
      making = false;
      registering = false;
      stopping = false;
      said.text = '';
    }
  });

  const map = $derived(server.map);
  const drawing = $derived(map ? draw(map) : null);
  const boxes = $derived(drawing ? [drawing.supervisor, ...(drawing.web ? [drawing.web] : []), ...drawing.boxes] : []);
  // One that is gone gives its place back to its service, then to the supervisor.
  const base = $derived(boxes.flatMap((box) => box.databases).find((one) => idOf(one.database) === selected));
  const chosen = $derived(boxes.find((box) => box.id === selected.split('>')[0]) ?? drawing?.supervisor);
  const stale = $derived(server.live !== 'on');
  const was_stopping = $derived(map?.supervisor.state === 'stopping');
  const reset = $derived(map?.supervisor.reset);

  const soon: [string, Key][] = [];
</script>

<svelte:window onhashchange={() => (screen = asked())} />

{#if server.user === 'loading'}
  <p class="splash" role="status">{t('app.loading')}</p>
{:else if server.user === 'out'}
  <Login />
{:else if server.session.own_default_password}
  <FirstPassword />
{:else}
  <div class={["page", { narrow }]}>
  <nav aria-label={t('nav.label')}>
    <div class="brand"><img src="/icon.svg" alt="" width="52" height="52" /><div class="word"><b>CMaNGOSv2</b><span>{t('app.brand')}</span></div></div>
    <h2 class="word">{t('nav.control')}</h2>
    {#each screens as one (one)}
      {#if one === 'data'}<h2 class="word">{t('nav.game')}</h2>{/if}
      <a href="#{one}" aria-current={screen === one ? 'page' : undefined} title={t(`nav.${one}`)}><Icon of={one} /><span class="word">{t(`nav.${one}`)}</span>{#if one === 'realms' && map?.realms}<em class="word">{map.realms.length}</em>{/if}</a>
    {/each}
    {#if soon.length}<h2 class="word">{t('nav.soon')}</h2>{/if}
    {#each soon as [icon, name] (name)}<span class="soon" title="{t(name)} · {t('nav.soon')}"><Icon of={icon} /><span class="word">{t(name)}</span></span>{/each}
    <span class="grow"></span>
    <div class="me">
      <a href="#preferences" aria-current={screen === 'preferences' ? 'page' : undefined} title={t('nav.preferences')}><i aria-hidden="true">{server.session.name?.slice(0, 1).toUpperCase()}</i><span class="word"><b>{server.session.name}</b>{t('nav.preferences')}</span></a>
      <button class="quiet" title={t('account.logout')} aria-label={t('account.logout')} onclick={logout}><Icon of="logout" size={19} /></button>
    </div>
  </nav>

  <main>
    <header class="bar">
      <h1>{t(`nav.${screen}`)}</h1>
      {#if drawing && !stale && (was_stopping || drawing.problems > 0)}
        <p class="summary {was_stopping ? 'busy' : 'warn'}" role="status">
          <svg viewBox="-10 -10 20 20" width="18" height="18"><Sign tone={was_stopping ? 'busy' : 'warn'} /></svg>
          {was_stopping ? t('summary.stopping') : drawing.problems === 1 ? t('summary.one') : t('summary.many', { count: drawing.problems })}
        </p>
      {/if}
      <span class="grow"></span>
      {#if server.session.default_password}
        <details class="notice">
          <summary><svg class="warn" viewBox="-10 -10 20 20" width="16" height="16"><Sign tone="warn" /></svg>{t('default.short')}</summary>
          <div>
            <p><b>{t('default.title')}</b> {t('default.text')}</p>
            <p>{t('default.other')}</p>
          </div>
        </details>
      {/if}
      <p class="live {server.live}" role="status"><i></i>{t(server.live === 'on' ? 'live.on' : server.live === 'connecting' ? 'live.connecting' : 'live.off')}</p>
      {#if screen === 'realms' && !place.realm}<button class="primary" disabled={stale || !map?.realms} onclick={() => (making = true)}><Icon of="add" size={18} />{t('realm.new')}</button>
      {:else if screen === 'accounts' && !among.name}<button class="primary" disabled={stale} onclick={() => (registering = true)}><Icon of="add" size={18} />{t('player.new')}</button>
      {:else if screen === 'overview'}<button class="red" disabled={stale || was_stopping || map?.supervisor.answer !== 'fresh'} onclick={() => (stopping = true)}><Icon of="power" size={18} />{t('do.shutdown')}</button>{/if}
    </header>
    {#if changed}<div class="banner ok" role="status"><p>{t('password.done')}</p><button onclick={() => (changed = false)}>{t('detail.close')}</button></div>{/if}
    {#if server.live === 'off' && map}
      <div class="banner bad" role="alert">
        <svg class="bad" viewBox="-10 -10 20 20" width="24" height="24"><Sign tone="bad" /></svg>
        <p><b>{t(server.ended ? 'live.stopped' : 'live.lost')}</b> {t('live.last', { time: clock(server.at) })}</p>
      </div>
    {:else if map}
      {#if reset?.state === 'halted'}<div class="banner bad" role="alert"><p>{t('alert.halted')}</p><button class="primary" onclick={() => order('service.resume', {}, 'order.resume')}>{t('do.resume')}</button></div>
      {:else if reset && reset.state !== 'normal' && reset.last?.fall}<div class="banner warn" role="alert"><p>{t('alert.resetting')}</p></div>{/if}
      {#if map.supervisor.answer !== 'fresh'}<div class="banner warn" role="alert"><p>{t('alert.supervisor')}</p></div>{/if}
    {/if}

    {#if screen === 'preferences'}
      <Preferences {narrow} onfold={fold} onpassword={() => (changing = true)} />
    {:else if map && screen === 'realms'}
      <Realms {map} live={!stale} bind:making />
    {:else if map && screen === 'accounts'}
      <Accounts {map} live={!stale} bind:making={registering} />
    {:else if screen === 'logs'}
      <Logs live={!stale} bind:paused />
    {:else if screen === 'data'}
      <Data live={!stale} />
    {:else if drawing && chosen}
      <div class={["figures", { stale }]}>
        <div class="figure login"><span><Icon of="clients" size={24} /></span><div><b>{count(map?.clients?.open)}</b>{t('figure.connected')}</div></div>
        <div class="figure store"><span><Icon of="realms" size={24} /></span><div><b>{count(drawing.realms.ready)} <small>/ {count(drawing.realms.all)}</small></b>{t('figure.realms')}</div></div>
        <div class="figure supervisor"><span><Icon of="arrivals" size={24} /></span><div><b>{count(map?.clients?.per_second)}</b>{t('figure.arrivals')}</div></div>
        <div class="figure social"><span><Icon of="memory" size={24} /></span><div><b>{memory(drawing.memory_kb || undefined)}</b>{t('figure.memory')}</div></div>
      </div>
      <div class="scene">
        <Map {drawing} {stale} {selected} onselect={(id) => (selected = id)} />
        <div class="chosen">
          {#if base}<BaseDetails {base} onselect={(id) => (selected = id)} />
          {:else}<Details box={chosen} halted={reset?.state === 'halted'} live={!stale && map?.supervisor.answer === 'fresh'} onselect={(id) => (selected = id)} />{/if}
        </div>
        <Events events={drawing.events} />
      </div>
    {:else}
      <p class="splash" role="status">{server.live === 'off' ? t('live.lost') : t('map.wait')}</p>
    {/if}
  </main>
  </div>
  {#if said.text}
    <div class="said {said.tone}" role={said.tone === 'bad' ? 'alert' : 'status'}>
      <svg viewBox="-10 -10 20 20" width="18" height="18"><Sign tone={said.tone} /></svg><p>{said.text}</p>
      <button class="quiet" onclick={() => (said.text = '')}>{t('detail.close')}</button>
    </div>
  {/if}
  {#if stopping}
    <Confirm title={t('ask.shutdown')} text={t('ask.shutdown.text')} action={t('do.shutdown')} red
      onanswer={(yes) => {
        stopping = false;
        if (yes) void order('service.shutdown', {}, 'order.shutdown');
      }} />
  {/if}
  {#if changing}
    <PasswordDialog
      onclose={(done) => {
        changing = false;
        changed ||= done;
      }}
    />
  {/if}
{/if}

<style>
  .page { display: grid; grid-template-columns: 248px minmax(0, 1fr); min-height: 100vh; }
  nav { position: sticky; top: 0; height: 100vh; overflow: auto; display: flex; flex-direction: column; gap: 6px; padding: 20px 14px; border-right: 1px solid var(--line); background: var(--side); }
  .brand { display: flex; align-items: center; gap: 12px; padding: 0 6px 18px; }
  .brand img { border-radius: 13px; }
  .brand b { display: block; font-size: 20px; line-height: 1.15; }
  .brand span { color: var(--muted); font-size: 14px; }
  nav h2 { margin: 16px 12px 2px; font-size: 13.5px; font-weight: 600; color: var(--muted); }
  nav a, .soon { display: flex; align-items: center; gap: 12px; padding: 10px 12px; border-radius: 10px; color: inherit; text-decoration: none; font-weight: 550; }
  nav a[aria-current] { background: var(--accent-strong); color: var(--on-accent); font-weight: 700; }
  nav a:focus-visible { outline: 2px solid var(--focus); outline-offset: 2px; }
  nav a em { margin-left: auto; font-style: normal; font-size: 14px; opacity: 0.8; }
  .soon { color: var(--muted); }
  .said { position: fixed; z-index: 3; right: 24px; bottom: 24px; max-width: min(460px, calc(100vw - 32px)); display: flex; align-items: center; gap: 12px; padding: 10px 10px 10px 16px; border: 1px solid var(--line-strong); border-radius: 12px; background: var(--surface); box-shadow: var(--shadow); }
  .said svg { flex: none; }
  .said p { margin: 0; overflow-wrap: anywhere; }
  .me { display: flex; align-items: center; gap: 4px; margin-top: 10px; }
  nav .me a { flex: 1; min-width: 0; padding: 8px 10px; }
  .me i { flex: none; width: 36px; height: 36px; border-radius: 10px; display: grid; place-items: center; font-style: normal; font-weight: 700; color: var(--accent); background: color-mix(in srgb, var(--accent) 22%, transparent); }
  .me a[aria-current] i { color: inherit; background: color-mix(in srgb, currentColor 16%, transparent); }
  .me a span { min-width: 0; font-size: 14px; line-height: 1.3; font-weight: 500; color: var(--muted); overflow: hidden; text-overflow: ellipsis; }
  .me a[aria-current] span { color: inherit; }
  .me b { display: block; font-size: 15.5px; color: var(--text); overflow: hidden; text-overflow: ellipsis; }
  .me a[aria-current] b { color: inherit; }
  .grow { flex: 1; }
  /* Reduced: the words are gone for the eye, not for who listens to the page. */
  @media (min-width: 801px) {
    .narrow { grid-template-columns: 76px minmax(0, 1fr); }
    .narrow nav { padding-inline: 12px; }
    .narrow .word { position: absolute; width: 1px; height: 1px; overflow: hidden; clip-path: inset(50%); }
    .narrow .brand { padding: 0 0 18px; }
    .narrow .me { flex-direction: column; }
    .narrow .me a { flex: none; width: 100%; }
    .narrow :is(nav a, .soon, nav button) { justify-content: center; padding-inline: 0; min-height: 42px; }
  }
  main { padding: 20px 28px 32px; display: grid; gap: 16px; align-content: start; max-width: 2360px; }
  .bar { display: flex; flex-wrap: wrap; align-items: center; gap: 6px 18px; }
  h1 { font-size: 30px; line-height: 1.15; margin: 0; }
  .summary, .live { display: flex; align-items: center; gap: 8px; margin: 0; }
  .summary { font-weight: 650; color: var(--tone); }
  .live { color: var(--muted); }
  .notice { position: relative; }
  .notice summary { display: flex; align-items: center; gap: 7px; padding: 4px 12px; border: 1px solid var(--line-strong); border-radius: 99px; font-size: 14px; cursor: pointer; list-style: none; }
  .notice summary::-webkit-details-marker { display: none; }
  .notice summary:hover { background: var(--surface-hover); }
  .notice summary:focus-visible { outline: 2px solid var(--focus); outline-offset: 2px; }
  .notice > div { position: absolute; z-index: 2; right: 0; top: calc(100% + 8px); width: min(340px, calc(100vw - 32px)); display: grid; gap: 12px; justify-items: start; padding: 16px; border: 1px solid var(--line-strong); border-radius: 12px; background: var(--surface); box-shadow: var(--shadow); font-size: 15px; }
  .notice p { margin: 0; overflow-wrap: anywhere; }
  .live i { width: 9px; height: 9px; border-radius: 50%; border: 2px solid var(--faint); }
  .live.on i { background: var(--ok); border-color: var(--ok); }
  .live.off i { border-color: var(--bad); }

  .figures { display: grid; grid-template-columns: repeat(4, minmax(0, 1fr)); gap: 14px; }
  .stale { filter: saturate(0.15); opacity: 0.6; }
  .figure { display: flex; align-items: center; gap: 14px; padding: 13px 18px; border-radius: 14px; background: var(--surface); color: var(--muted); font-size: 15px; }
  .figure > span { width: 46px; height: 46px; border-radius: 12px; display: grid; place-items: center; flex: none; color: var(--own); background: color-mix(in srgb, var(--own) 20%, transparent); }
  .figure b { display: block; font-size: 28px; line-height: 1.15; color: var(--text); }
  .figure small { font-size: 16px; font-weight: 500; color: var(--muted); }
  .scene { display: grid; grid-template-columns: minmax(0, 1fr) 380px; grid-template-rows: auto 1fr; gap: 16px; align-items: start; }
  .chosen { grid-column: 2; grid-row: 1 / 3; }
  /* Not enough room beside the map: under it. */
  @media (max-width: 1850px) {
    .scene { grid-template-columns: minmax(0, 1fr) minmax(0, 1fr); }
    .scene > :global(.net) { grid-column: 1 / 3; }
    .chosen { grid-column: 1; grid-row: 2; }
  }
  @media (max-width: 1100px) { .figures { grid-template-columns: repeat(2, minmax(0, 1fr)); } }
  @media (max-width: 800px) {
    .page { grid-template-columns: minmax(0, 1fr); align-content: start; }
    nav { position: static; height: auto; border-right: 0; border-bottom: 1px solid var(--line); padding: 14px 16px; flex-flow: row wrap; align-items: center; }
    nav h2, .soon, nav .grow { display: none; }
    .me { margin: 0 0 0 auto; }
    .brand { width: 100%; padding-bottom: 6px; }
    nav a { padding: 8px 12px; }
    main { padding: 16px; }
    .bar .grow { display: none; }
    .notice > div { right: auto; left: 0; }
    .scene { display: flex; flex-direction: column; align-items: stretch; }
  }
</style>
