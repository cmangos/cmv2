// The few requests the page makes. The session is in a cookie no script can read.
export interface Session {
  name: string | null;
  default_password: boolean;
  own_default_password?: boolean;
}

// `code`: what the server said, or "network" when it said nothing.
export class Refused extends Error {
  constructor(readonly code: string) {
    super(code);
  }
}

async function send(path: string, init: RequestInit = {}): Promise<Session> {
  let reply: Response;
  try {
    reply = await fetch(path, { ...init, cache: 'no-store', credentials: 'same-origin', signal: AbortSignal.timeout(15_000) });
  } catch {
    throw new Refused('network');
  }
  const said = await reply.json().catch(() => ({}));
  if (!reply.ok) throw new Refused(typeof said.error === 'string' ? said.error : String(reply.status));
  return said as Session;
}

function post(path: string, body: Record<string, string>): Promise<Session> {
  return send(path, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json', 'X-CM-Request': '1' },
    body: JSON.stringify(body),
  });
}

export const api = {
  session: () => send('/api/session'),
  login: (name: string, password: string) => post('/api/login', { name, password }),
  logout: () => post('/api/logout', {}),
  password: (current: string, password: string) => post('/api/password', { current, password }),
};
