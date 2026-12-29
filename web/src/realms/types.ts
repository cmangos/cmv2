// What the services answer about who plays, and the atlas. It is said in their sources (src/map/Players.h, src/web/gamedata/GameData.h),
// whose tests read this file: a member that is only here, or only there, fails them.
export interface Spot {
  id: number;
  map: number;
  zone: number;
  x: number;
  y: number;
  z: number;
}
export interface Player {
  id: number;
  name: string;
  level: number;
  race: number;
  class: number;
  gender: number;
  account: string;
  entered_at: number;
  map: number;
  zone: number;
  x: number;
  y: number;
  z: number;
}
export interface PlayerList {
  players: Player[];
  total: number;
}

export interface Picture {
  image: string;
  floor: number;
  width: number;
  height: number;
  left: number;
  right: number;
  top: number;
  bottom: number;
}
export interface Zone {
  area: number;
  map: number;
  name: string;
  images: Picture[];
}
export interface Moved {
  map: number;
  min_x: number;
  max_x: number;
  min_y: number;
  max_y: number;
  add_x: number;
  add_y: number;
}
export interface Grid {
  side: number;
  size: number;
  runs: number[];
}
export interface Continent {
  map: number;
  name: string;
  images: Picture[];
  zones: Zone[];
  moved: Moved[];
  grid: Grid | null;
}
export interface Atlas {
  continents: Continent[];
  areas: Record<string, string>;
  maps: Record<string, string>;
  races: Record<string, string>;
  classes: Record<string, string>;
  redo?: string;
}
