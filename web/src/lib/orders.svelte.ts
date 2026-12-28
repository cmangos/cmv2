// What the page asks of the server, and what is said of it afterwards.
import { api, Refused } from './api.ts';
import { has, t, type Key } from './i18n.svelte.ts';

export type Args = Record<string, string | number | boolean>;
export const said = $state<{ text: string; tone: 'ok' | 'bad' }>({ text: '', tone: 'ok' });
let timer = 0;

export function say(text: string, tone: 'ok' | 'bad' = 'ok') {
  clearTimeout(timer);
  said.text = text;
  said.tone = tone;
  // What went wrong stays until it is closed.
  if (tone === 'ok') timer = window.setTimeout(() => (said.text = ''), 6000);
}

// Why something was refused: in our words, or in those of the service.
export function whyNot(failure: unknown): string {
  if (!(failure instanceof Refused)) return t('error.other', { code: 'page' });
  const key = `error.${failure.code}`;
  if (has(key)) return t(key);
  return failure.message ? t('error.said', { message: failure.message }) : t('error.other', { code: failure.code });
}

// True: done, and `done` was said.
export async function order(name: string, args: Args, done: Key, values: Record<string, string> = {}): Promise<boolean> {
  try {
    await api.order(name, args);
    say(t(done, values));
    return true;
  } catch (failure) {
    say(whyNot(failure), 'bad');
    return false;
  }
}
