# CMV2

A World of Warcraft server, written from scratch in C++. **Early work: nothing to run yet.**

The plan:

- One program, `cm`. Started alone, it runs the whole server; started with a role, it runs one part of it, on the same machine or on another one.
- WotLK (3.3.5a) first, then TBC (2.4.3) and Vanilla (1.12.1).
- Mods are written in Lua and turned on with a setting: nothing to compile.

## License

MIT, see [LICENSE](LICENSE). No game data is included: you need your own game client.
