# CMV2

A World of Warcraft server, written from scratch in C++. **Early work: its processes start, and wait for something to do.**

The plan:

- One program, `cm`. Started alone, it runs the whole server; started with a role, it runs one part of it, on the same machine or on another one.
- WotLK (3.3.5a) first, then TBC (2.4.3) and Vanilla (1.12.1).
- Mods are written in Lua and turned on with a setting: nothing to compile.

## Building

CMake 3.25, a C++23 compiler (GCC 14, Clang 19, Visual Studio 2022) and OpenSSL 3. The rest is downloaded if it is missing,
but for libpq (PostgreSQL): without it, `cm` is built for SQLite and MySQL / MariaDB only.

```
cmake --preset release
cmake --build --preset release
ctest --preset release
```

On Windows: `cmake -B build -G "Visual Studio 17 2022" -A x64`, then `cmake --build build --config Release`.

## Running

```
cm                                  the whole server; Ctrl-C stops it
cm status                           is everything running?
cm log follow all                   what it does, as it does it
cm log level store debug --for 5m   more details, for a while, without a restart
cm service restart login            one service; the others are not touched
cm stop                             stops everything in order
cm help                             the rest
```

Its databases, keys and logs are in the folder `data`, beside the program (`--data <dir>` for another one).

## License

MIT, see [LICENSE](LICENSE). No game data is included: you need your own game client.
