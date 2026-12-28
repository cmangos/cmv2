import { kept, keep } from './storage.ts';

export type Theme = 'auto' | 'dark' | 'light';
export const themes: Theme[] = ['auto', 'dark', 'light'];

const wanted = kept('theme') as Theme | null;
export const theme = $state<{ value: Theme }>({ value: wanted && themes.includes(wanted) ? wanted : 'auto' });

const system = matchMedia('(prefers-color-scheme: light)');
function apply() {
  const light = theme.value === 'light' || (theme.value === 'auto' && system.matches);
  document.documentElement.dataset.theme = light ? 'light' : 'dark';
}
system.addEventListener('change', apply);
apply();

export function setTheme(value: Theme) {
  theme.value = value;
  keep('theme', value);
  apply();
}
