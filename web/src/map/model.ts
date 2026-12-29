// From what the server sent to what is shown: the boxes, the lines between them, how each one is. No text here.
import type { Answer, Clients, Database, History, ServerMap, Service, Supervisor } from './types.ts';

// ok: fine; busy: it will be soon; off: on purpose; warn, bad: to look at; unknown: nobody says.
export type Tone = 'ok' | 'busy' | 'off' | 'warn' | 'bad' | 'unknown';
export type Line = 'up' | 'down' | 'unknown';

export interface Box {
  id: string; // "login", "clients"
  tone: Tone;
  state: string; // the key of its text: "state.ready"
  service?: Service | Supervisor;
  databases: Base[];
  clients?: Clients;
}

export interface Base {
  database: Database;
  tone: Tone;
  state: string; // "health.healthy"
}

export interface Edge {
  kind: 'login_store' | 'clients' | 'login_relay' | 'relay_map';
  from: string;
  to: string;
  line: Line;
  active: boolean; // something passed since the last map
}

export interface Event extends History {
  service: string;
}

export interface Drawing {
  supervisor: Box;
  web?: Box; // beside the game, as the supervisor
  boxes: Box[]; // in the way of a player: the clients, then the services of the game
  edges: Edge[];
  events: Event[]; // the last first
  problems: number;
  realms: { ready: number; all: number };
  memory_kb: number;
}

const game = ['login', 'store', 'social', 'relay', 'map'];

const tones: Record<string, Tone> = {
  ready: 'ok',
  launching: 'busy',
  loading: 'busy',
  stopping: 'busy',
  not_started: 'busy',
  held: 'off',
  stopped: 'off',
  not_ready: 'warn',
  silent: 'warn',
  crashed: 'bad',
  given_up: 'bad',
  unknown: 'unknown',
};

function stateOf(one: { state?: string; answer: Answer }): string {
  const state = one.state?.replaceAll(' ', '_');
  if (state === undefined) return one.answer === 'silent' ? 'silent' : 'unknown';
  if (one.answer === 'silent' && state === 'ready') return 'silent';
  return state in tones ? state : 'unknown';
}

function baseOf(database: Database, supervisor_known: boolean): Base {
  const known = database.owner === 'supervisor' ? supervisor_known : database.health !== undefined;
  const health = !known ? 'unknown' : (database.health ?? 'open');
  const tone: Tone = !known ? 'unknown' : health === 'healthy' || health === 'open' ? 'ok' : health === 'stopped' ? 'off' : health === 'closed' ? 'bad' : 'warn';
  return { database, tone, state: `health.${health}` };
}

export function draw(map: ServerMap): Drawing {
  const watcher = map.supervisor;
  const is_known = watcher.answer === 'fresh';
  const basesOf = (owner: string) => map.databases.filter((one) => one.owner === owner).map((one) => baseOf(one, is_known));

  const is_normal = !watcher.reset || watcher.reset.state === 'normal';
  const state = watcher.reset?.state === 'halted' ? 'stopped' : is_known ? stateOf(watcher) : 'silent';
  const supervisor: Box = { id: 'supervisor', tone: !is_known || !is_normal ? 'warn' : tones[state]!, state: `state.${state}`, service: watcher, databases: basesOf('supervisor') };

  const boxOf = (name: string): Box | undefined => {
    const service = map.services.find((one) => one.name === name);
    if (!service) return undefined;
    const state = stateOf(service);
    const lacks = state === 'ready' && (service.no_creation?.length ?? 0) > 0;
    const tone = (service.memory_alarm || lacks) && state === 'ready' ? 'warn' : tones[state]!;
    return { id: name, tone, state: lacks ? 'state.no_creation' : `state.${state}`, service, databases: basesOf(name) };
  };
  const services = game.map(boxOf).filter((one) => one !== undefined);
  const web = boxOf('web');

  const known = map.clients;
  const is_closed = known?.not_listening !== undefined;
  const clients: Box = {
    id: 'clients', clients: known ?? {}, databases: [],
    tone: !known ? 'unknown' : is_closed ? 'bad' : 'ok', state: !known ? 'state.unknown' : is_closed ? 'door.closed' : 'door.open',
  };
  const boxes = [clients, ...services];
  const edges: Edge[] = [
    { kind: 'clients', from: 'clients', to: 'login', line: !known ? 'unknown' : is_closed ? 'down' : 'up', active: (known?.per_second ?? 0) > 0 },
    { kind: 'login_store', from: 'login', to: 'store', line: map.login_store, active: false }, // not measured
    { kind: 'login_relay', from: 'login', to: 'relay', line: map.login_relay ?? 'unknown', active: false },
    { kind: 'relay_map', from: 'relay', to: 'map', line: map.relay_map ?? 'unknown', active: false },
  ];

  const all = [supervisor, ...(web ? [web] : []), ...boxes];
  const looked = (tone: Tone) => tone === 'warn' || tone === 'bad';
  const realms = map.databases.flatMap((one) => one.realms ?? []);
  return {
    supervisor, web, boxes, edges,
    events: map.services.flatMap((one) => (one.history ?? []).map((event) => ({ ...event, service: one.name }))).sort((a, b) => b.at - a.at).slice(0, 8),
    problems: [...all, ...all.flatMap((box) => box.databases)].filter((one) => looked(one.tone)).length + (map.login_store === 'down' ? 1 : 0) + (map.login_relay === 'down' ? 1 : 0) + (map.relay_map === 'down' ? 1 : 0),
    realms: { ready: realms.filter((one) => one.ready).length, all: realms.length },
    memory_kb: all.reduce((sum, box) => sum + (box.service?.memory_kb ?? 0), 0),
  };
}

// What a database is chosen by: one file may be named by two services.
export const idOf = (database: Database) => `${database.owner}>${database.path}`;

// "/srv/data/store.db" -> "store.db"; "mysql://cm:***@host:3306/game" -> "game".
export function shortPlace(path: string): string {
  return path.split(/[\\/]/).filter(Boolean).at(-1) ?? path;
}
