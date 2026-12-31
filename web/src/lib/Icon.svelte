<script lang="ts">
  // The picture of a thing, the same everywhere.
  import ArrowLeft from '@lucide/svelte/icons/arrow-left';
  import X from '@lucide/svelte/icons/x';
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
  import Bird from '@lucide/svelte/icons/bird';
  import Copy from '@lucide/svelte/icons/copy';
  import Cross from '@lucide/svelte/icons/cross';
  import Flag from '@lucide/svelte/icons/flag';
  import Gem from '@lucide/svelte/icons/gem';
  import GitFork from '@lucide/svelte/icons/git-fork';
  import Globe from '@lucide/svelte/icons/globe';
  import Layers from '@lucide/svelte/icons/layers';
  import MapPicture from '@lucide/svelte/icons/map';
  import Mountain from '@lucide/svelte/icons/mountain';
  import PawPrint from '@lucide/svelte/icons/paw-print';
  import Sparkles from '@lucide/svelte/icons/sparkles';
  import Ban from '@lucide/svelte/icons/ban';
  import Pause from '@lucide/svelte/icons/pause';
  import Search from '@lucide/svelte/icons/search';
  import UserRound from '@lucide/svelte/icons/user-round';
  import Trash2 from '@lucide/svelte/icons/trash-2';
  import Undo2 from '@lucide/svelte/icons/undo-2';
  import Users from '@lucide/svelte/icons/users';
  import SlidersHorizontal from '@lucide/svelte/icons/sliders-horizontal';
  import Star from '@lucide/svelte/icons/star';
  import Skull from '@lucide/svelte/icons/skull';
  import Eye from '@lucide/svelte/icons/eye';
  import Megaphone from '@lucide/svelte/icons/megaphone';
  import Swords from '@lucide/svelte/icons/swords';
  import Shield from '@lucide/svelte/icons/shield';
  import HeartPulse from '@lucide/svelte/icons/heart-pulse';
  import Zap from '@lucide/svelte/icons/zap';
  import ChevronsDown from '@lucide/svelte/icons/chevrons-down';
  import CloudRain from '@lucide/svelte/icons/cloud-rain';

  let { of, size = 22 }: { of: string; size?: number } = $props();

  const icons = {
    supervisor: ShieldCheck, login: KeyRound, store: Database, social: MessagesSquare, web: PanelsTopLeft, relay: DoorOpen, map: Mountain, clients: Monitor,
    overview: LayoutDashboard, realms: Castle, accounts: Users, logs: ScrollText, arrivals: Activity, memory: MemoryStick, logout: LogOut, password: KeyRound,
    start: Play, restart: RefreshCw, stop: Square, power: Power, add: Plus, edit: Pencil, lock: Lock, unlock: LockOpen,
    back: ArrowLeft, close: X, search: Search, ban: Ban, account: UserRound, pause: Pause, trash: Trash2, restore: Undo2, authenticator: ShieldCheck,
    data: Globe, spells: Sparkles, items: Gem, creatures: PawPrint, zones: MapPicture, factions: Flag, talents: GitFork, skill: Layers, copy: Copy, flight: Bird, graveyard: Cross,
    rules: SlidersHorizontal, xp: Star, death: Skull, sight: Eye, chat: Megaphone, duel: Swords, combat: Shield, cast: Sparkles, regen: HeartPulse, rage: Zap, fall: ChevronsDown, weather: CloudRain,
  };
  const Picture = $derived(icons[of as keyof typeof icons] ?? Server);
</script>

<Picture {size} aria-hidden="true" />
