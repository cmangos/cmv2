// Who is logged in, and the map of the server as it comes. A connection that is lost is made again by itself, for as long as the
// page is open.
import { api, Refused, type Session } from './api.ts';
import type { ServerMap } from '../map/types.ts';

export const server = $state<{
  user: 'loading' | 'out' | 'in';
  session: Session;
  over: boolean; // logged out by the server
  live: 'connecting' | 'on' | 'off';
  ended: boolean; // it said so before it went: stopped, not lost
  map: ServerMap | null; // the last one, even when the server is gone
  at: number; // when it came
}>({
  user: 'loading',
  session: { name: null, default_password: false },
  over: false,
  live: 'connecting',
  ended: false,
  map: null,
  at: 0,
});

// Why the server closes a connection.
const session_over = 4001;
const going_away = 1001;
let socket: WebSocket | null = null;
let timer = 0;
let failures = 0;

function enter(session: Session) {
  server.session = session;
  if (session.name === null) {
    leave(server.user === 'in');
    return;
  }
  server.over = false;
  server.user = 'in';
  // With its first password, a session changes it and does nothing else: there is no map to wait for.
  if (session.own_default_password) disconnect();
  else connect();
}

function leave(over: boolean) {
  disconnect();
  server.over = over;
  server.map = null;
  server.user = 'out';
}

function disconnect() {
  clearTimeout(timer);
  const old = socket;
  socket = null;
  old?.close();
}

function connect() {
  disconnect();
  server.live = 'connecting';
  const mine = new WebSocket(`${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}/ws?asked=${Date.now()}`); // when: the server's log tells how long the browser kept it
  socket = mine;
  let watch = 0;
  // Nothing for a while: the machine went away without a word.
  const alive = (patience = 15_000) => {
    clearTimeout(watch);
    watch = window.setTimeout(() => mine.close(), patience);
  };
  // Not open yet: after a few failures, Firefox waits before it tries, up to a minute and longer each time. To give up meanwhile
  // counts as one more failure: it would never come back.
  alive(75_000);
  mine.onopen = () => alive();
  mine.onmessage = (event) => {
    if (socket !== mine) return;
    alive();
    failures = 0;
    const said = JSON.parse(String(event.data)) as { default_password: boolean; map: ServerMap };
    server.session.default_password = said.default_password;
    server.map = said.map;
    server.at = Date.now();
    server.live = 'on';
  };
  mine.onclose = (event) => {
    clearTimeout(watch);
    if (socket !== mine) return;
    socket = null;
    server.live = 'off';
    server.ended = event.code === going_away;
    if (event.code === session_over) void ask();
    else timer = window.setTimeout(ask, Math.min(1000 * 2 ** failures++, 5000));
  };
}

// The server may have come back with another version of this page: a tab left open would go on with the old one. Reloaded once
// only for each version, whatever a cache in between answers.
async function isReplaced(): Promise<boolean> {
  const mine = document.querySelector<HTMLScriptElement>('script[type=module]')?.getAttribute('src');
  try {
    const now = /<script type="module"[^>]* src="([^"]+)"/.exec(await (await fetch('/', { cache: 'no-store' })).text())?.[1];
    if (!mine || !now || now === mine || sessionStorage.getItem('reloaded') === now) return false;
    sessionStorage.setItem('reloaded', now);
    return true;
  } catch {
    return false; // it matters less than the rest
  }
}

// Is the server there, and are we still in? A WebSocket that fails does not say why.
async function ask() {
  try {
    const session = await api.session();
    if (await isReplaced()) return location.reload();
    enter(session);
  } catch {
    timer = window.setTimeout(ask, Math.min(1000 * 2 ** failures++, 5000));
    if (server.user === 'in') server.live = 'off';
  }
}

export async function start() {
  await ask();
}

export async function login(name: string, password: string) {
  enter(await api.login(name, password));
}

export async function logout() {
  try {
    await api.logout();
  } catch (error) {
    if (!(error instanceof Refused)) throw error;
  }
  leave(false);
  void api.session().then((session) => (server.session = session), () => {});
}

// The server ends every session, this one too, and gives this browser a new one: the old connection must not take it for the end.
export async function changePassword(current: string, password: string) {
  disconnect();
  try {
    server.session = await api.password(current, password);
  } finally {
    if (!server.session.own_default_password) connect();
  }
}
