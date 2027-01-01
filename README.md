# CMV2

A World of Warcraft server, written from scratch in C++. **Early work: you can walk in an empty world and talk with the others in it, no more.**

The plan:

- One program, `cm`. Started alone, it runs the whole server; started with a role, it runs one part of it, on the same machine or on another one.
- WotLK (3.3.5a) first, then TBC (2.4.3) and Vanilla (1.12.1).
- Mods are written in Lua and turned on with a setting: nothing to compile.

## Where it is

| | |
|---|---|
| Databases: SQLite, MySQL / MariaDB, PostgreSQL | done |
| Links between its processes: encrypted, or a local socket on one machine | done |
| Starts its services, watches them, restarts one that falls, stops everything in order | done |
| Command line: status, settings, logs followed live | done |
| Login: the 1.12.1, 2.4.3 and 3.3.5a clients log in and see the realms; accounts, bans, authenticator codes | done |
| Administration page: a living map of the server; its services, its realms and the accounts of the players managed from there; its logs; the data of the game | done |
| `cm_extract`: what the server needs of your own client (tables and texts, icons, painted maps, terrain and its buildings, what stops a body of the doors, the chests, the ships) | done |
| Characters: made, listed, renamed and deleted from the game, with the three clients | done |
| Characters: kept, and saved while they are played: nothing lost, nothing twice, whatever falls | done |
| Items, banks and mail: a thing is in one place only, whatever falls | done |
| Whispers, friends, `/who`, channels, groups and raids, guilds (no bank yet), whatever falls | done |
| What one carries and wears: moved, split, destroyed, the bank, what one begins with. The numbers of the items come from a file you make (`src/gamedata/ItemCards.h`) | done, no merchant yet |
| Talents, in the three versions; two sets of them and glyphs in 3.3.5a. Which spells they change comes, before 3.3.5a, from a file you may make (`src/game/spells/ClassMasks.h`) | done, no trainer yet |
| Dying: the ghost, the graveyard, the corpse taken back, another player's resurrection, falls. Whom each graveyard serves comes from a file you may make (`src/gamedata/Graveyards.h`) | done, no spirit healer yet |
| The dungeon finder of 3.3.5a: roles, queue, proposal, party, votes | done, up to the door: no dungeon is open yet |
| Letters between players: items, money, cash on delivery, sent back, kept as an item, to anyone of the realm wherever he is | done; no mailbox in the world yet: a game master puts one down, `.mailbox` |
| Two players trade: items and money, for the two or for neither, whatever falls | done, no enchantment of what the last place shows yet |
| Reputations with the factions, war and peace; titles; helm and cloak hidden; looking at another player | done, no way to win one yet but a game master's |
| Tickets to the game masters, in the three versions; the calendar of 3.3.5a: events, guests, answers, those of a guild | done; no letter says yet that an event is gone |
| Entering the world, still empty: walking, seeing each other, talking around, and coming back where one was, whatever falls | done |
| A new core for the maps, what lives in them, mods in Lua | **next** |

It is written for Linux, Windows and macOS.

## Building

CMake 3.25, Ninja, a C and C++23 compiler (GCC 14, Clang 19, Visual Studio 2022) and OpenSSL 3. The rest is downloaded if it is
missing, but for libpq (PostgreSQL): without it, `cm` is built for SQLite and MySQL / MariaDB only.

On Ubuntu 24.04, whose usual compiler is too old (hence `CC` and `CXX`, needed the first time only):

```
sudo apt install git cmake ninja-build gcc-14 g++-14 libssl-dev libpq-dev
git clone https://github.com/cmangos/cmv2.git
cd cmv2
CC=gcc-14 CXX=g++-14 cmake --preset release
```

Elsewhere, `cmake --preset release` alone if your compiler is one of these. Then:

```
cmake --build --preset release      a few minutes; the program is build/release/bin/cm
ctest --preset release              the tests, if you like: those of the MySQL and PostgreSQL servers are skipped
```

On Windows: `cmake -B build -G "Visual Studio 17 2022" -A x64`, then `cmake --build build --config Release`.

## Running

From the folder of the program, `build/release/bin` (type `./cm` there, or `cm` on Windows); in another terminal for all but the first:

```
cm                                  the whole server; Ctrl-C stops it
cm status                           is everything running?
cm log follow all                   what it does, as it does it
cm log level store debug --for 5m   more details, for a while, without a restart
cm packets start bob --for 10m      what the client of bob sends and is sent, in data/packets (.pkt)
cm service restart login            one service; the others are not touched
cm account create <name>            an account; the password is asked
cm account set <name> --clients tbc only this client may use it (any: every client, as at first)
cm account history <name>           its last logons and bans, and the other accounts of its addresses
cm account delete <name>            to the trash: for 30 days (account.trash_days) cm account restore <name> gives it back, then it is
                                    erased with its characters. cm account erase <name>, cm account empty_trash: at once
cm realm list                       a new server has three: CM Vanilla, CM TBC and CM WoTLK, for players on the same PC
cm realm set "CM TBC" --address <ip>  as players reach it, from other PCs
cm realm set "CM TBC" --max_players 500  full from 500 on: game masters, and who was just there, still come in (0: no limit)
cm realm set "CM TBC" --motd "Welcome!\nHave fun"  the message of the day, for who enters the world: two lines here ("": none)
cm realm create <name>              one more, for 3.3.5a (--expansion tbc or classic: another version), on port 3724
                                    --database test.db, or mysql://user@host/name --password <it>: its characters there
                                     or --port <port>: two realms of one version cannot share a port, those of different ones can
cm char list                        the characters of a realm; show, rename, delete, restore
cm char erase <number>              a deleted one, for good; it goes by itself after 30 days (characters.trash_days)
cm player list                      who plays now, and where; kick <name>: disconnected, its character saved
cm char ask_name <name>             its player gives it another name before it enters the world again
cm char resume <name>               it was set aside, its map having written what it cannot hold: it can be played again
cm guild create <guild> <leader>    a guild, without a charter; list, show, disband
cm ticket list                      what the players wrote to the game masters; show, assign and note
cm ticket close <number> "<answer>" answered: its player reads it at once, or when he comes back
cm web account add <name>           who may open the administration page (not the accounts of the players)
cm stop                             stops everything in order
cm help                             the rest
```

A database on another machine: end its address with `?tls=verify`, or `?ca=/path/of/ca.pem` for an authority of yours. Without it, `cm`
does not check that it gives its password to the right server.

Its databases, keys and logs are in the folder `data`, beside the program (`--data <dir>` for another one).

## The files of the client

The server comes with nothing of Blizzard's: `cm_extract`, built beside `cm`, makes what it needs from your own clients
(1.12.1, 2.4.3, 3.3.5a). It never writes in them, and takes a few seconds for each. Keep what it makes for yourself.

Without them the server runs, and players log in and play the characters they have, but cannot make any: `cm status`, the log and
the administration page say what is missing and what to type. A running server takes them as soon as they are there. Where a new
character begins, its health, its mana, its first action bar, what a level gives and what it takes are not in the client: the
program has them, and writes them in the database of the accounts and the realms. What you want otherwise, for all your realms or
for one, goes beside them in its table `rule_change`, by `cm rule`: `cm rule set` for a rule that is a number, `cm rule cell set` for
a value of one of these tables (`cm rule cell set experience 1/10 experience 5000 --realm 2`; `cm rule tables` lists them). Those who
play have it within a second, an update keeps it, and the original comes back when you take it away.

The players come on two ports: 3724 (login) and 8085 (the game, one port for the three versions). Both must be open to them.

The tables and their texts, for the three versions and every language extracted, are in one SQLite file, `client.db`. Its columns
have the names the community knows them by, those of [WoWDBDefs](https://github.com/wowdev/WoWDBDefs), whom we thank; nothing of
its files is in ours.

```
cm_extract --client "/games/World of Warcraft" --client /games/tbc     into the folder data/client, beside the program
cm_extract --client /games/tbc --only icons,maps                       some parts only: database, icons, maps, terrain, objects
cm_extract --client /games/wotlk --locale frFR                         for a client that has several languages
```

## The administration page

`cm` serves it on http://127.0.0.1:8090/: every service, its database, the links between them, as they live. From there, one
starts, restarts and stops the services, makes, changes, locks and closes the realms, makes, changes and bans the accounts of the
players, puts them in the trash, takes them back or erases them; who asked what is in the log of `cm web`. A realm opens on the
painted maps of its continents: its players are there, where they are, live. The last lines of every log are there to read, and the
data of the game (spells, items, zones, talents...) once `cm_extract` has taken them from your client. The first account is `admin`, password `cmangos`.
It serves to choose another one, and for nothing else; until then (there, or `cm web account password admin`), the page opens on the
machine of the server only.

```
cm setting set web.address 0.0.0.0 --service web        from other machines too: put it behind HTTPS
cm setting set web.names cm.example.org --service web   the name it is opened by, if it is not its address
cm setting set web.proxies 127.0.0.1 --service web      the address of the HTTPS proxy in front of it, here on the same machine
cm setting set web.port 8091 --service web
```

It is there as soon as `cm` is built: the sources hold it ready-made, in `web/dist`. To change it, one needs Node.js (20.19, 22.12 or
newer), and commits what was built with the change:

```
cd web
npm ci
npm run build                       writes web/dist
cmake --build --preset release      copies it to the folder web, beside cm
```

Its libraries and fonts keep their own licences: see `licenses.txt` beside the built page.

## License

MIT, see [LICENSE](LICENSE). No game data is included: you need your own game client.
