// The few requests the page makes. The session is in a cookie no script can read.
export interface Session {
  name: string | null;
  default_password: boolean;
  own_default_password?: boolean;
}

export type Level = 'error' | 'warning' | 'info' | 'basic' | 'detail' | 'debug';
export interface LogLine {
  n: number;
  at: number; // Unix time, in milliseconds
  from: string;
  level: Level;
  text: string;
  missing?: number; // instead of a text: as many lines that never came
}
export interface LogAnswer {
  run: number;
  next: number;
  more: boolean;
  lost: boolean;
  following: boolean;
  lines: LogLine[];
}

// `code`: what the server said, or "network" when it said nothing; `message`: its words, if it has some.
export class Refused extends Error {
  constructor(readonly code: string, message = '') {
    super(message);
  }
}

async function send<T>(path: string, init: RequestInit = {}, patience = 15_000): Promise<T> {
  let reply: Response;
  try {
    reply = await fetch(path, { ...init, cache: 'no-store', credentials: 'same-origin', signal: AbortSignal.timeout(patience) });
  } catch {
    throw new Refused('network');
  }
  const said = await reply.json().catch(() => ({}));
  if (!reply.ok) throw new Refused(typeof said.error === 'string' ? said.error : String(reply.status), typeof said.message === 'string' ? said.message : '');
  return said as T;
}

function post<T>(path: string, body: object, patience?: number): Promise<T> {
  return send<T>(path, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json', 'X-CM-Request': '1' },
    body: JSON.stringify(body),
  }, patience);
}

export const api = {
  session: () => send<Session>('/api/session'),
  login: (name: string, password: string) => post<Session>('/api/login', { name, password }),
  logout: () => post<object>('/api/logout', {}),
  password: (current: string, password: string) => post<Session>('/api/password', { current, password }),
  // Those of Orders.h, in the sources of the server; it waits 30 s for a service. Answers what the service did.
  order: async <T = unknown>(name: string, args: Record<string, string | number | boolean>): Promise<T> =>
    (await post<{ data: T }>('/api/order', { name, args }, 40_000)).data,
  // What came since the last answer (LogTail.h).
  logs: (asked: { run?: number; after?: number; detail?: boolean }) => post<LogAnswer>('/api/logs', asked),
  // A question about the game (GameData.h).
  game: <T>(question: object) => post<T>('/api/game', question),
};
