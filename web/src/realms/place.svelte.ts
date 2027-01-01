// Where one is among the realms: #realms (the list), #realms/3 (a realm), #realms/3/players, #realms/3/live/c0 (a continent, by its
// map), #realms/3/live/z12 (a zone, by its area), #realms/3/rules, #realms/rules (those of all the realms), /advanced likewise, and who is looked at: #realms/3/live/z12/p45, or #realms/3/live/p45, wherever it goes.
export const views = ['live', 'players', 'rules', 'advanced'] as const;
export type View = (typeof views)[number];
export interface Place {
  realm: number; // 0: the list
  view: View;
  continent: number | null;
  zone: number | null;
  player: number | null;
}

function asked(): Place {
  const [screen, realm, view, ...rest] = location.hash.slice(1).split('/');
  const out: Place = { realm: 0, view: 'live', continent: null, zone: null, player: null };
  if (screen === 'realms' && (realm === 'rules' || realm === 'advanced')) return { ...out, view: realm };
  if (screen !== 'realms' || !/^\d{1,3}$/.test(realm ?? '')) return out;
  out.realm = Number(realm);
  out.view = views.find((one) => one === view) ?? 'live';
  if (out.view === 'live')
    for (const part of rest) {
      const [, kind, number] = /^([czp])(\d{1,10})$/.exec(part) ?? [];
      if (kind) out[kind === 'c' ? 'continent' : kind === 'z' ? 'zone' : 'player'] = Number(number);
    }
  return out;
}

// Only changed by the address.
export const place = $state(asked());
addEventListener('hashchange', () => Object.assign(place, asked()));

export function href(to: Partial<Place> & { realm: number }): string {
  if (to.view === 'rules' || to.view === 'advanced') return to.realm ? `#realms/${to.realm}/${to.view}` : `#realms/${to.view}`;
  if (to.view === 'players') return `#realms/${to.realm}/players`;
  const on = to.zone != null ? `/z${to.zone}` : to.continent != null ? `/c${to.continent}` : '';
  const who = to.player != null ? `/p${to.player}` : '';
  return `#realms/${to.realm}${on || who ? `/live${on}${who}` : ''}`;
}
export const go = (to: Partial<Place> & { realm: number }) => (location.hash = href(to));
