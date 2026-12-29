// Who is where on the painted maps. The world's x grows to the north, its y to the west: on a picture, up and to the left.
// Everything on a picture is in hundredths of its sides.
import type { Atlas, Continent, Grid, Picture, Player, Zone } from './types.ts';

export interface Point {
  x: number;
  y: number;
}
export interface At {
  left: number;
  top: number;
}

export const onPicture = (picture: Picture, { x, y }: Point): At => ({
  left: ((picture.left - y) / (picture.left - picture.right)) * 100,
  top: ((picture.top - x) / (picture.top - picture.bottom)) * 100,
});
export const inWorld = (picture: Picture, at: At): Point => ({
  x: picture.top - ((picture.top - picture.bottom) * at.top) / 100,
  y: picture.left - ((picture.left - picture.right) * at.left) / 100,
});
const isIn = ({ left, top }: At) => left >= 0 && left <= 100 && top >= 0 && top <= 100;

// A point of any map, on the continent where it is painted: the lands of the blood elves and of the draenei are painted on the old
// continents, while their map is that of Outland.
function onContinents(atlas: Atlas, map: number, point: Point): { continent: Continent; point: Point } | null {
  for (const continent of atlas.continents)
    for (const part of continent.moved)
      if (part.map === map && point.x >= part.min_x && point.x <= part.max_x && point.y >= part.min_y && point.y <= part.max_y)
        return { continent, point: { x: point.x + part.add_x, y: point.y + part.add_y } };
  const continent = atlas.continents.find((one) => one.map === map);
  return continent ? { continent, point } : null;
}

// Null: in a dungeon, or anywhere the client has no continent painted.
export function placeOf(atlas: Atlas, player: Player): { continent: Continent; at: At } | null {
  const found = onContinents(atlas, player.map, player);
  const picture = found?.continent.images[0];
  if (!found || !picture) return null;
  const at = onPicture(picture, found.point);
  return isIn(at) ? { continent: found.continent, at } : null;
}
export function placeInZone(zone: Zone, picture: Picture, player: Player): At | null {
  if (player.map !== zone.map) return null;
  const at = onPicture(picture, player);
  return isIn(at) ? at : null;
}

// --- The zones of a continent ---

export interface Box {
  left: number;
  top: number;
  right: number;
  bottom: number;
}
export interface Lands {
  zones: { zone: Zone; box: Box }[];
  small: { zone: Zone; box: Box }[]; // those that the grid does not have: a few cities
  squares: Int32Array | null; // the zone of each, by rows
}

const boxOf = (picture: Picture, atlas: Atlas, zone: Zone): Box | null => {
  let box = null as Box | null;
  for (const image of zone.images) {
    const first = onContinents(atlas, zone.map, { x: (image.top + image.bottom) / 2, y: (image.left + image.right) / 2 });
    if (!first) continue;
    const add = { x: first.point.x - (image.top + image.bottom) / 2, y: first.point.y - (image.left + image.right) / 2 };
    const a = onPicture(picture, { x: image.top + add.x, y: image.left + add.y });
    const b = onPicture(picture, { x: image.bottom + add.x, y: image.right + add.y });
    box = { left: Math.min(box?.left ?? a.left, a.left), top: Math.min(box?.top ?? a.top, a.top), right: Math.max(box?.right ?? b.left, b.left), bottom: Math.max(box?.bottom ?? b.top, b.top) };
  }
  return box;
};

export function landsOf(atlas: Atlas, continent: Continent): Lands {
  const picture = continent.images[0];
  const zones = picture ? continent.zones.flatMap((zone) => { const box = boxOf(picture, atlas, zone); return box ? [{ zone, box }] : []; }) : [];
  if (!continent.grid) return { zones, small: [], squares: null };
  const { side, runs } = continent.grid;
  const squares = new Int32Array(side * side);
  for (let i = 0, at = 0; i < runs.length; i += 2) squares.fill(runs[i]!, at, (at += runs[i + 1]!));
  const there = new Set(squares);
  return { zones, small: zones.filter(({ zone }) => !there.has(zone.area)), squares };
}

const inBox = (box: Box, at: At) => at.left >= box.left && at.left <= box.right && at.top >= box.top && at.top <= box.bottom;

export function zoneAt(lands: Lands, continent: Continent, at: At): Zone | null {
  const picture = continent.images[0];
  if (!picture) return null;
  if (lands.squares && continent.grid) {
    const city = lands.small.find(({ box }) => inBox(box, at));
    if (city) return city.zone;
    const { side, size } = continent.grid;
    const { x, y } = inWorld(picture, at);
    const row = Math.floor(side / 2 - x / size), column = Math.floor(side / 2 - y / size);
    const area = row >= 0 && row < side && column >= 0 && column < side ? lands.squares[row * side + column] : 0;
    return area ? (lands.zones.find(({ zone }) => zone.area === area)?.zone ?? null) : null;
  }
  // The pictures of the zones cross each other: the one whose middle is the nearest, a small one before a large one.
  let best: Zone | null = null;
  let nearest = Infinity;
  for (const { zone, box } of lands.zones) {
    if (!inBox(box, at)) continue;
    const width = box.right - box.left, height = box.bottom - box.top;
    const far = Math.hypot((at.left - (box.left + box.right) / 2) / width, (at.top - (box.top + box.bottom) / 2) / height) + width / 80;
    if (far < nearest) [best, nearest] = [zone, far];
  }
  return best;
}

// What is lit under the pointer: the land of a zone, and the line around it. Without a grid, or for a city, its rectangle.
export function shapeOf(lands: Lands, continent: Continent, zone: Zone): { land: string; edge: string } | null {
  const picture = continent.images[0];
  const box = lands.zones.find((one) => one.zone === zone)?.box;
  if (!picture || !box) return null;
  const { squares } = lands;
  if (!squares || !continent.grid || lands.small.some((one) => one.zone === zone)) {
    const all = `M${box.left} ${box.top}H${box.right}V${box.bottom}H${box.left}Z`;
    return { land: all, edge: all };
  }
  const { side, size }: Grid = continent.grid;
  const at = (row: number, column: number) => onPicture(picture, { x: (side / 2 - row) * size, y: (side / 2 - column) * size });
  const is = (row: number, column: number) => row >= 0 && row < side && column >= 0 && column < side && squares[row * side + column] === zone.area;
  const round = (value: number) => value.toFixed(3);
  let land = '', edge = '';
  for (let row = 0; row < side; row++)
    for (let column = 0; column < side; column++) {
      if (!is(row, column)) continue;
      const a = at(row, column), b = at(row + 1, column + 1);
      land += `M${round(a.left)} ${round(a.top)}H${round(b.left)}V${round(b.top)}H${round(a.left)}Z`;
      if (!is(row - 1, column)) edge += `M${round(a.left)} ${round(a.top)}H${round(b.left)}`;
      if (!is(row + 1, column)) edge += `M${round(a.left)} ${round(b.top)}H${round(b.left)}`;
      if (!is(row, column - 1)) edge += `M${round(a.left)} ${round(a.top)}V${round(b.top)}`;
      if (!is(row, column + 1)) edge += `M${round(b.left)} ${round(a.top)}V${round(b.top)}`;
    }
  return { land, edge };
}

// --- Too close to each other ---

export interface Dot {
  at: At;
  players: Player[];
}

// Those that would cover each other are one dot with their number; `width` and `height`: of the picture on the screen, in pixels.
export function gather(all: { player: Player; at: At }[], width: number, height: number, reach = 30): Dot[] {
  const dots: (Dot & { x: number; y: number })[] = [];
  const near = new Map<string, number[]>();
  for (const { player, at } of all) {
    const x = (at.left * width) / 100, y = (at.top * height) / 100;
    const column = Math.floor(x / reach), row = Math.floor(y / reach);
    let found = -1;
    for (let i = column - 1; i <= column + 1 && found < 0; i++)
      for (let j = row - 1; j <= row + 1 && found < 0; j++)
        found = near.get(`${i},${j}`)?.find((one) => Math.hypot(dots[one]!.x - x, dots[one]!.y - y) < reach) ?? -1;
    if (found >= 0) dots[found]!.players.push(player);
    else {
      const key = `${column},${row}`;
      near.set(key, [...(near.get(key) ?? []), dots.length]);
      dots.push({ at, players: [player], x, y });
    }
  }
  return dots;
}
