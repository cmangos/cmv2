// What `cm web` sends (ServerMap.h in its sources). A number that is absent is not known.
export type Answer = 'none_yet' | 'fresh' | 'silent' | 'away';

export interface History {
  at: number;
  event: 'started' | 'stopped' | 'crashed';
  pid: number;
  exit_code?: number;
  detail?: string;
}

export interface Service {
  name: string;
  answer: Answer;
  why?: string;
  state?: string;
  detail?: string;
  held?: boolean;
  given_up?: boolean;
  pid?: number;
  version?: string;
  memory_kb?: number;
  memory_alarm?: boolean;
  uptime?: number;
  changed_at?: number;
  failures?: number;
  restarts?: number;
  link?: 'local' | 'network';
  history?: History[];
  pages?: number;
}

export interface Supervisor extends Service {
  started_at?: number;
  reset?: {
    state: 'normal' | 'stopping' | 'starting' | 'halted';
    era: number;
    waits_for_administrator: boolean;
    last?: { at: number; cause: string; fall: boolean };
  };
}

export interface Realm {
  realm: number;
  name?: string; // login says it
  expansion: number;
  ready?: boolean;
  why_not?: string;
}

export interface Database {
  owner: string;
  path: string;
  engine: string;
  common?: boolean;
  health?: 'healthy' | 'degraded' | 'stopped' | 'closed';
  reason?: string;
  detail?: string;
  waiting?: number;
  failed?: number;
  retries?: number;
  per_second?: number;
  commit_us_p50?: number;
  commit_us_p99?: number;
  realms?: Realm[];
}

export interface Clients {
  address?: string;
  port?: number;
  not_listening?: string;
  open?: number;
  pending?: number;
  waiting?: number;
  connections?: number;
  logins?: number;
  reconnects?: number;
  wrong_passwords?: number;
  refused?: number;
  per_second?: number;
}

export interface ServerMap {
  period_ms: number;
  supervisor: Supervisor;
  services: Service[];
  databases: Database[];
  clients?: Clients;
  login_store: 'up' | 'down' | 'unknown';
}
