import { en, type Key } from './en.ts';
import { fr } from './fr.ts';
import { kept, keep } from './storage.ts';

const texts = { en, fr } as const;
export type Language = keyof typeof texts;
export const languages: { code: Language; name: string }[] = [
  { code: 'en', name: 'English' },
  { code: 'fr', name: 'Français' },
];

const known = (code: string | null): code is Language => code !== null && Object.hasOwn(texts, code);

// The first language of the browser that the page speaks, or English.
function ofBrowser(): Language {
  return navigator.languages.map((one) => one.toLowerCase().split('-')[0]!).find(known) ?? 'en';
}

// `wanted`: what was chosen; `code`: what is shown.
const wanted = kept('language');
export const language = $state<{ wanted: Language | 'auto'; code: Language }>({ wanted: known(wanted) ? wanted : 'auto', code: 'en' });

function apply() {
  language.code = language.wanted === 'auto' ? ofBrowser() : language.wanted;
  document.documentElement.lang = language.code;
}
addEventListener('languagechange', apply);
apply();

export function setLanguage(value: Language | 'auto') {
  language.wanted = value;
  keep('language', value);
  apply();
}

export type { Key };
export const has = (key: string): key is Key => key in en;

export function t(key: Key, values: Record<string, string | number> = {}): string {
  return texts[language.code][key].replace(/\{(\w+)\}/g, (all, name: string) => String(values[name] ?? all));
}
