// The few requests the page makes. The session is in a cookie no script can read.
export interface Session {
  name: string | null;
  default_password: boolean;
  own_default_password?: boolean;
}

// `code`: what the server said, or "network" when it said nothing; `message`: its words, if it has some.
export class Refused extends Error {
  constructor(readonly code: string, message = '') {
    super(message);
  }
}

async function send(path: string, init: RequestInit = {}, patience = 15_000): Promise<Session> {
  let reply: Response;
  try {
    reply = await fetch(path, { ...init, cache: 'no-store', credentials: 'same-origin', signal: AbortSignal.timeout(patience) });
  } catch {
    throw new Refused('network');
  }
  const said = await reply.json().catch(() => ({}));
  if (!reply.ok) throw new Refused(typeof said.error === 'string' ? said.error : String(reply.status), typeof said.message === 'string' ? said.message : '');
  return said as Session;
}

function post(path: string, body: object, patience?: number): Promise<Session> {
  return send(path, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json', 'X-CM-Request': '1' },
    body: JSON.stringify(body),
  }, patience);
}

export const api = {
  session: () => send('/api/session'),
  login: (name: string, password: string) => post('/api/login', { name, password }),
  logout: () => post('/api/logout', {}),
  password: (current: string, password: string) => post('/api/password', { current, password }),
  // Those of Orders.h, in the sources of the server; it waits 30 s for a service.
  order: async (name: string, args: Record<string, string | number | boolean>): Promise<void> => {
    await post('/api/order', { name, args }, 40_000);
  },
};
