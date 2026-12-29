// Where one is among the accounts: #accounts (the list), #accounts/ALICE (an account), #accounts/ALICE/logons, #accounts/ALICE/bans.
export const views = ['characters', 'logons', 'bans'] as const;
export type View = (typeof views)[number];

function asked(): { name: string; view: View } {
  const [screen, name = '', view] = location.hash.slice(1).split('/');
  if (screen !== 'accounts') return { name: '', view: 'characters' };
  let known = '';
  try {
    known = decodeURIComponent(name);
  } catch {
    // an address nobody made: the list
  }
  return { name: known, view: views.find((one) => one === view) ?? 'characters' };
}

// Only changed by the address.
export const place = $state(asked());
addEventListener('hashchange', () => Object.assign(place, asked()));

export const href = (name: string, view: View = 'characters') => `#accounts/${encodeURIComponent(name)}${view === 'characters' ? '' : `/${view}`}`;
export const go = (name: string) => (location.hash = name ? href(name) : 'accounts');
