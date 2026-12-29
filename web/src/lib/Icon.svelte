<script lang="ts">
  // The picture of a thing, the same everywhere.
  import Activity from '@lucide/svelte/icons/activity';
  import DoorOpen from '@lucide/svelte/icons/door-open';
  import Castle from '@lucide/svelte/icons/castle';
  import Database from '@lucide/svelte/icons/database';
  import KeyRound from '@lucide/svelte/icons/key-round';
  import LogOut from '@lucide/svelte/icons/log-out';
  import LayoutDashboard from '@lucide/svelte/icons/layout-dashboard';
  import MemoryStick from '@lucide/svelte/icons/memory-stick';
  import MessagesSquare from '@lucide/svelte/icons/messages-square';
  import Monitor from '@lucide/svelte/icons/monitor';
  import PanelLeftClose from '@lucide/svelte/icons/panel-left-close';
  import PanelLeftOpen from '@lucide/svelte/icons/panel-left-open';
  import PanelsTopLeft from '@lucide/svelte/icons/panels-top-left';
  import ScrollText from '@lucide/svelte/icons/scroll-text';
  import Server from '@lucide/svelte/icons/server';
  import ShieldCheck from '@lucide/svelte/icons/shield-check';
  import LockOpen from '@lucide/svelte/icons/lock-open';
  import Lock from '@lucide/svelte/icons/lock';
  import Pencil from '@lucide/svelte/icons/pencil';
  import Play from '@lucide/svelte/icons/play';
  import Plus from '@lucide/svelte/icons/plus';
  import Power from '@lucide/svelte/icons/power';
  import RefreshCw from '@lucide/svelte/icons/refresh-cw';
  import Square from '@lucide/svelte/icons/square';
  import Users from '@lucide/svelte/icons/users';

  let { of, size = 22 }: { of: string; size?: number } = $props();

  const icons = {
    supervisor: ShieldCheck, login: KeyRound, store: Database, social: MessagesSquare, web: PanelsTopLeft, relay: DoorOpen, clients: Monitor,
    overview: LayoutDashboard, realms: Castle, accounts: Users, logs: ScrollText, arrivals: Activity, memory: MemoryStick, logout: LogOut, password: KeyRound,
    reduce: PanelLeftClose, widen: PanelLeftOpen,
    start: Play, restart: RefreshCw, stop: Square, power: Power, add: Plus, edit: Pencil, lock: Lock, unlock: LockOpen,
  };
  const Picture = $derived(icons[of as keyof typeof icons] ?? Server);
</script>

<Picture {size} aria-hidden="true" />
