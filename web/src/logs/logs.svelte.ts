// The last lines of every service, asked for every second while they are looked at, and kept while the page is open.
import { api, Refused, type LogLine } from '../lib/api.ts';
import { whyNot } from '../lib/orders.svelte.ts';

const kept = 4000;
export const logs = $state<{
  lines: LogLine[]; // the oldest first
  following: boolean; // the supervisor sends them
  lost: boolean; // some went before they were read
  error: string;
  read: boolean; // once at least
}>({ lines: [], following: true, lost: false, error: '', read: false });

// Each line is set once: Svelte has nothing to watch inside.
let run = 0;
let after = 0;
let had_detail = false;

function take(lines: LogLine[], from_start: boolean) {
  const all = from_start ? lines : logs.lines.concat(lines);
  logs.lines = all.length > kept ? all.slice(-kept) : all;
}

// Until what it answers is called.
export function follow(detail: boolean): () => void {
  let stopped = false;
  let timer = 0;
  // The finer lines that were there before they were asked for: everything is read again.
  if (detail && !had_detail) after = 0;
  had_detail = detail;
  async function next() {
    let soon = false;
    try {
      const got = await api.logs({ run, after, detail });
      if (stopped) return;
      const from_start = after === 0 || got.run !== run;
      logs.lost = got.lost || (logs.lost && !from_start);
      if (from_start || got.lines.length) take(got.lines, from_start);
      run = got.run;
      after = got.next;
      logs.following = got.following;
      logs.error = '';
      logs.read = true;
      soon = got.more;
    } catch (failure) {
      if (stopped) return;
      // The page as a whole says when the server is away.
      logs.error = failure instanceof Refused && failure.code === 'network' ? '' : whyNot(failure);
    }
    timer = window.setTimeout(next, soon ? 0 : 1000);
  }
  void next();
  return () => {
    stopped = true;
    clearTimeout(timer);
  };
}
