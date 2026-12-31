<script lang="ts">
  // The rules of the game a server may have otherwise: for one realm, or for all of them (0). Changed here, they hold a second later.
  import { untrack } from 'svelte';
  import { api } from '../lib/api.ts';
  import { ago } from '../lib/format.ts';
  import Icon from '../lib/Icon.svelte';
  import { t, has } from '../lib/i18n.svelte.ts';
  import { order, say, whyNot } from '../lib/orders.svelte.ts';
  import type { RealmInfo } from '../map/types.ts';
  import { colors } from './model.ts';
  import { href } from './place.svelte.ts';
  import { colorOf, differs, groupOf, helpOf, iconOf, inherited, mine, others, rank, setOn, shown, stepOf, titleOf, typed, unitOf, type Rule } from './rules.ts';

  let { realms, realm, can }: { realms: RealmInfo[]; realm: number; can: boolean } = $props();

  let rules = $state.raw<Rule[] | null>(null);
  let error = $state('');
  let search = $state('');
  let only = $state(false);
  let group = $state('');
  let open = $state('');
  let drafts = $state<Record<string, string>>({}); // typed, not sent yet
  let wrong = $state('');
  let turn = 0;
  const timers = new Map<string, number>();
  const busy = new Set<string>(); // the rules whose order is under way: one at a time for each
  const again = new Set<string>(); // of these, those to be sent once more behind it

  const where = $derived(realm ? (realms.find((one) => one.realm === realm)?.name ?? String(realm)) : t('rules.all'));
  const groups = $derived([...new Set((rules ?? []).map(groupOf))].sort((a, b) => rank(a) - rank(b)));
  const fold = (text: string) => text.toLowerCase().normalize('NFD').replace(/[\u0300-\u036f]/g, '');
  const found = $derived((rules ?? []).filter((one) => (!group || groupOf(one) === group) && (!only || differs(one)) &&
    fold(`${one.name} ${titleOf(one)} ${helpOf(one)} ${nameOf(groupOf(one))}`).includes(fold(search.trim()))));

  function nameOf(of: string) {
    const key = `rules.of.${of}`;
    return has(key) ? t(key) : of;
  }
  function wordsOf(of: string) {
    const key = `rules.of.${of}.help`;
    return has(key) ? t(key) : '';
  }
  const own = (of: number) => (rules ?? []).filter((one) => setOn(one, of)).length;
  const worth = (name: string) => Number(rules?.find((one) => one.name === name)?.value ?? 1);
  const example = (kind: string) => shown(Math.round(100 * worth('xp.rate') * worth(`xp.rate_${kind}`)));

  async function read() {
    const now = ++turn;
    try {
      const got = await api.order<{ rules: Rule[] }>('rule.list', { details: true, ...(realm ? { realm: String(realm) } : {}) });
      if (now === turn) [rules, error] = [got.rules, ''];
    } catch (failure) {
      if (now === turn) error = whyNot(failure);
    }
  }
  // The realm comes anew with each word of the server: only another one, or the right to change it, begins again. What is typed would be gone else.
  const which = $derived(realm);
  const may = $derived(can);
  $effect(() => {
    void which;
    void may;
    untrack(() => {
      drafts = {};
      wrong = '';
      void read();
    });
    const back = () => { if (!document.hidden) void read(); };
    document.addEventListener('visibilitychange', back);
    return () => {
      document.removeEventListener('visibilitychange', back);
      for (const timer of timers.values()) clearTimeout(timer);
      timers.clear();
      turn++;
    };
  });

  // What is typed is sent when one leaves the box; what is clicked, once one stops clicking.
  function type(rule: Rule, text: string, wait: number) {
    drafts[rule.name] = text;
    wrong = '';
    clearTimeout(timers.get(rule.name));
    timers.set(rule.name, window.setTimeout(() => void send(rule.name), wait));
  }
  function step(rule: Rule, way: number) {
    const from = typed(drafts[rule.name] ?? '');
    const next = (Number.isNaN(from) ? mine(rule, realm) : from) + way * stepOf(rule);
    type(rule, shown(Math.min(Number(rule.max), Math.max(Number(rule.min), next))), 600);
  }
  function reset(rule: Rule) {
    drafts[rule.name] = String(inherited(rule, realm));
    void send(rule.name);
  }
  // What changes while the answer is awaited stays in its box, and is sent behind it. By its name: the rules are read again meanwhile.
  async function send(name: string) {
    clearTimeout(timers.get(name));
    if (busy.has(name)) return void again.add(name);
    const rule = rules?.find((one) => one.name === name);
    const text = drafts[name];
    if (!rule || text === undefined) return;
    const value = typed(text);
    if (!(value >= Number(rule.min) && value <= Number(rule.max))) {
      wrong = name;
      return say(t('rules.wrong', { name: titleOf(rule), min: shown(rule.min), max: shown(rule.max) }), 'bad');
    }
    const like_the_others = value === inherited(rule, realm);
    if (like_the_others ? setOn(rule, realm) : value !== mine(rule, realm)) {
      busy.add(name);
      const done = await order(like_the_others ? 'rule.reset' : 'rule.set', { name, ...(like_the_others ? {} : { value: String(value) }), ...(realm ? { realm: String(realm) } : {}) },
        'rules.done', { name: titleOf(rule), value: `${shown(value)} ${unitOf(rule)}`, where });
      if (done) await read();
      busy.delete(name);
    }
    if (drafts[name] === text) delete drafts[name];
    if (again.delete(name)) await send(name);
  }
</script>

<nav class="where" aria-label={t('world.view.rules')}>
  <a class="items" href={href({ realm: 0, view: 'rules' })} aria-current={realm === 0 ? 'page' : undefined}>{t('rules.all')}{#if own(0)}<em>{own(0)}</em>{/if}</a>
  {#each realms as one (one.realm)}
    <a class={colors[one.expansion ?? 2]} href={href({ realm: one.realm, view: 'rules' })} aria-current={realm === one.realm ? 'page' : undefined}>{one.name}{#if own(one.realm)}<em>{own(one.realm)}</em>{/if}</a>
  {/each}
</nav>

{#if error}<div class="banner warn" role="status"><p>{error}</p></div>{/if}
{#if rules}
  <div class="tools">
    <label class="search"><Icon of="search" size={18} /><input bind:value={search} placeholder={t('rules.search')} aria-label={t('rules.search')} /></label>
    <button aria-pressed={only} onclick={() => (only = !only)}>{t('rules.differs')} <em>{rules.filter(differs).length}</em></button>
    {#each groups as one (one)}
      <button class={colorOf(one)} aria-pressed={group === one} onclick={() => (group = group === one ? '' : one)}><Icon of={iconOf(one)} size={17} />{nameOf(one)}</button>
    {/each}
  </div>

  <div class="cards">
    {#each groups as one (one)}
      {const its = $derived(found.filter((rule) => groupOf(rule) === one))}
      {#if its.length}
        <section class={['card', colorOf(one)]} aria-label={nameOf(one)}>
          <header><span class="tile"><Icon of={iconOf(one)} size={22} /></span><div><h3>{nameOf(one)}</h3><p>{wordsOf(one)}</p></div></header>
          {#if one === 'xp'}
            <p class="example">{t('rules.example')} <span>{t('rules.example.kill')} <b>{example('kill')}</b></span> <span>{t('rules.example.quest')} <b>{example('quest')}</b></span> <span>{t('rules.example.explore')} <b>{example('explore')}</b></span></p>
          {/if}
          {#each its as rule (rule.name)}
            {const here = $derived(setOn(rule, realm))}
            {const every = $derived(realm ? setOn(rule, 0) : undefined)}
            {const more = $derived(others(rule, realm))}
            <div class="rule">
              <div class={['row', { changed: here, wrong: wrong === rule.name }]}>
                <button class="what" aria-expanded={open === rule.name} onclick={() => (open = open === rule.name ? '' : rule.name)}>
                  <b>{titleOf(rule)}
                    {#each more as other, i (i)}<span class="from event">{other.by.replace(/^\S+ /, '')}{other['multiplies by'] !== undefined ? ` ×${shown(other['multiplies by'])}` : ''}</span>{/each}
                    {#if here}<span class={['from', realm ? 'own' : 'all']}>{t(realm ? 'rules.here' : 'rules.changed')}</span>{:else if every}<span class="from all">{t('rules.all')}</span>{/if}</b>
                  {#if helpOf(rule)}<small>{helpOf(rule)}</small>{/if}
                </button>
                <div class="edit">
                  {#if more.length}<span class="was">{t('rules.in_force', { value: shown(rule.value) })}</span>
                  {:else if here}<button class="reset" disabled={!can} onclick={() => reset(rule)}>{t(every ? 'rules.like_all' : 'rules.reset')}</button>
                  {:else if differs(rule)}<span class="was">{t('rules.original', { value: shown(rule.original) })}</span>{/if}
                  <div class="number">
                    <button aria-label={t('rules.less')} disabled={!can} onclick={() => step(rule, -1)}>−</button>
                    <input inputmode="decimal" autocomplete="off" aria-label={titleOf(rule)} disabled={!can} value={drafts[rule.name] ?? shown(mine(rule, realm))}
                      oninput={(event) => type(rule, event.currentTarget.value, 60_000)} onblur={() => void send(rule.name)}
                      onkeydown={(event) => { if (event.key === 'Enter') void send(rule.name); else if (event.key === 'Escape') { clearTimeout(timers.get(rule.name)); delete drafts[rule.name]; wrong = ''; } }} />
                    <span>{unitOf(rule)}</span>
                    <button aria-label={t('rules.more')} disabled={!can} onclick={() => step(rule, 1)}>+</button>
                  </div>
                </div>
              </div>
              {#if open === rule.name}
                <div class="more">
                  <div class="layers">
                    <div class={{ last: !here && !every && !more.length }}>{t('rules.layer.original')}<b>{shown(rule.original)}</b></div><i>→</i>
                    {#if realm}
                      <div class={{ last: !here && every && !more.length, none: !every }}>{t('rules.all')}<b>{every ? shown(every.sets!) : t('rules.layer.same')}</b></div><i>→</i>
                    {/if}
                    <div class={{ last: here && !more.length, none: !here }}>{where}<b>{here ? shown(here.sets!) : t('rules.layer.same')}</b></div>
                    {#each more as other, i (i)}<i>→</i><div>{other.by.replace(/^\S+ /, '')}<b>{other.sets !== undefined ? shown(other.sets) : `×${shown(other['multiplies by']!)}`}</b></div>{/each}
                    {#if more.length}<i>→</i><div class="last">{t('rules.layer.now')}<b>{shown(rule.value)}</b></div>{/if}
                  </div>
                  <p>{t('rules.bounds', { min: shown(rule.min), max: shown(rule.max) })}{#if here}{' '}{t('rules.by', { who: here.by.replace(/^\S+ /, ''), when: ago(here.at) })}{/if}</p>
                  <code>cm rule set {rule.name} {mine(rule, realm)}{realm ? ` --realm ${realm}` : ''}</code>
                </div>
              {/if}
            </div>
          {/each}
        </section>
      {/if}
    {/each}
  </div>
  {#if !found.length}<p class="panel nothing">{t('rules.none')}</p>{/if}
{/if}

<style>
  .where { display: flex; flex-wrap: wrap; gap: 8px; }
  .where a { display: flex; align-items: center; gap: 9px; padding: 9px 14px; border: 1px solid var(--line); border-radius: 11px; background: var(--surface); color: var(--text-2); font-weight: 650; text-decoration: none; }
  .where a::before { content: ''; width: 10px; height: 10px; border-radius: 50%; background: var(--own); }
  .where a:hover { background: var(--surface-hover); }
  .where a[aria-current] { border-color: var(--own); background: color-mix(in srgb, var(--own) 16%, var(--surface)); color: var(--text); }
  em { font-style: normal; font-size: 13.5px; color: var(--muted); }
  .where em { color: var(--accent); }
  .tools { display: flex; flex-wrap: wrap; align-items: center; gap: 9px; margin: 14px 0; }
  .search { display: flex; align-items: center; gap: 9px; flex: 0 1 300px; min-width: 200px; padding: 0 13px; border: 1px solid var(--line-strong); border-radius: 11px; background: var(--surface); color: var(--muted); }
  .search input { width: 100%; padding: 9px 0; border: 0; background: none; color: var(--text); outline: 0; }
  .search:focus-within { border-color: var(--focus); }
  .tools button { display: flex; align-items: center; gap: 8px; padding: 6px 13px; border-color: var(--line); border-radius: 20px; font-weight: 600; color: var(--text-2); }
  .tools button :global(svg) { color: var(--own); }
  .tools button[aria-pressed='true'] { border-color: var(--accent); background: color-mix(in srgb, var(--accent) 17%, var(--surface)); color: var(--text); }
  .cards { columns: 2 560px; column-gap: 16px; }
  .card { break-inside: avoid; margin-bottom: 16px; background: var(--surface); border-radius: 16px; overflow: hidden; }
  header { display: flex; align-items: center; gap: 13px; padding: 15px 18px; }
  header .tile { width: 42px; height: 42px; }
  h3 { margin: 0; font-size: 19px; }
  header p { margin: 0; font-size: 14.5px; color: var(--muted); }
  .example { display: flex; flex-wrap: wrap; gap: 4px 20px; margin: 0 18px 14px; padding: 10px 15px; border-radius: 11px; background: var(--surface-dim); color: var(--text-2); }
  .example b { font-size: 17px; color: var(--text); }
  .rule { border-top: 1px solid var(--line); }
  .row { display: grid; grid-template-columns: minmax(0, 1fr) auto; align-items: center; gap: 6px 18px; padding: 11px 18px; }
  .row:hover { background: var(--surface-hover); }
  .what { padding: 0; border: 0; background: none; text-align: left; }
  .what b { display: flex; flex-wrap: wrap; align-items: center; gap: 4px 9px; font-weight: 650; }
  small { display: block; margin-top: 1px; font-size: 14.5px; color: var(--muted); }
  .from { padding: 1px 10px; border-radius: 20px; font-size: 12.5px; font-weight: 700; white-space: nowrap; color: var(--tint); background: color-mix(in srgb, var(--tint) 15%, transparent); }
  .from.own { --tint: var(--accent); }
  .from.all { --tint: var(--warn); }
  .from.event { --tint: var(--ok); }
  .edit { display: flex; align-items: center; gap: 10px; }
  .was { font-size: 14px; color: var(--muted); white-space: nowrap; }
  .reset { padding: 5px 10px; font-size: 14px; font-weight: 600; color: var(--text-2); white-space: nowrap; }
  .number { display: flex; align-items: center; border: 1px solid var(--line-strong); border-radius: 11px; background: var(--surface-dim); overflow: hidden; }
  .number:focus-within { border-color: var(--focus); }
  .changed .number { border-color: color-mix(in srgb, var(--accent) 60%, var(--line-strong)); }
  .wrong .number { border-color: var(--bad); }
  .number button { width: 36px; height: 42px; padding: 0; border: 0; border-radius: 0; background: none; font-size: 20px; color: var(--muted); }
  .number button:hover:enabled { background: var(--surface-hover); color: var(--text); }
  .number input { width: 62px; padding: 0; border: 0; background: none; outline: 0; text-align: right; font-size: 18px; font-weight: 700; }
  .number span { min-width: 36px; padding: 0 4px 0 7px; font-size: 14.5px; color: var(--muted); }
  .more { display: grid; gap: 10px; padding: 4px 18px 16px; }
  .more p { margin: 0; font-size: 14.5px; color: var(--muted); }
  .layers { display: flex; flex-wrap: wrap; gap: 8px; }
  .layers div { padding: 8px 14px; border: 1px solid var(--line); border-radius: 11px; background: var(--surface-dim); font-size: 14px; color: var(--muted); }
  .layers b { display: block; font-size: 18px; color: var(--text); }
  .layers .last { border-color: var(--accent); }
  .layers .none b { font-weight: 500; color: var(--muted); }
  .layers i { align-self: center; font-style: normal; color: var(--muted); }
  code { justify-self: start; max-width: 100%; overflow-x: auto; padding: 7px 11px; border-radius: 8px; background: var(--surface-dim); font: 14px var(--mono); color: var(--text-2); }
  .nothing { text-align: center; color: var(--muted); }
  @media (max-width: 700px) { .row { grid-template-columns: 1fr; } }
</style>
