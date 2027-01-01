# wrathblood

A World of Warcraft 3.3.5a client written in [Blood](https://blood-lang.org), for people and for AI agents. It's a port of [WrathPlus](https://github.com/artivus-labs/wrathplus), built to use very little CPU and memory, so that one machine can run a lot of clients.

**This is an alpha.** You can log in, quest, fight, trade and chat, with the game's own interface and your addons. A lot is still missing or barely tested: see [What's missing](#whats-missing).

## Performance

Ten characters questing by themselves. Both clients run the same script on the same server, and both draw the world and the game's interface at the same size and view distance:

| | WrathPlus | wrathblood |
|---|---:|---:|
| CPU, 1280x720 at 30 fps | 872%* | 142% |
| CPU, 640x360 at 5 fps | 177% | 34% |
| Memory | 32 GB | 13 GB |

100% is one full CPU core. *It got to 25 fps, and wrathblood to 30.

Agents that don't need pictures can go without them in wrathblood, many in one process. That way 1,000 characters took 2 cores and 1.7 GB, and 2,000 took 5 cores and 4 GB.

Test setup and caveats: [docs/BENCHMARKS.md](docs/BENCHMARKS.md).

## Getting started

You need a Mac with Apple silicon, [Blood](https://blood-lang.org) and a 3.3.5a (build 12340) game client. Linux is untested.

```sh
git clone https://github.com/Shard/wrathblood && cd wrathblood
tools/build

out/wrathblood setup     # asks where the game is and which server to play on
out/wrathblood play
```

You don't have a server? [Leyline](https://github.com/Shard/leyline) runs on the same machine. It needs [AzerothCore's extracted game data](https://www.azerothcore.org/wiki/server-setup):

```sh
git clone https://github.com/Shard/leyline && cd leyline
./setup /path/to/data
tools/play account yourname    # asks for a password
tools/play server
```

`wrathblood setup` suggests Leyline's address, so just press Enter there.

Cmd+Enter switches between a window and full screen. The game's own video options have the rest: resolution, windowed full screen, view distance, shadows, textures. Addons go into `~/.wrathblood/AddOns`. Your settings are kept in `~/.wrathblood` too. Gamepads work as soon as you plug one in: see [docs/GAMEPAD.md](docs/GAMEPAD.md). For mods with models, textures, table rows, new animations and code of their own, see [docs/MODDING.md](docs/MODDING.md).

## Agents

```sh
out/wrathblood agent --help    # one character, without a window
out/wrathblood host --help     # many characters, behind one port
out/wrathblood watch alice     # look over a character's shoulder while it plays
```

An agent plays with Lua over HTTP. The control port works like WrathPlus's, and WrathPlus's Lua library for questing, fighting and travelling is built in. Set `WRATHPLUS_CLIENT` to the `wrathblood` program and WrathPlus's own agent tools start it instead.

[docs/HOSTING.md](docs/HOSTING.md) shows how to run one or many. [docs/CAMERAS.md](docs/CAMERAS.md) is about watching, streaming and recording them.

## What's missing

- **Proof at high levels.** Agents have only played by themselves up to about level 6. Dungeons, raids, battlegrounds and arenas have their windows and functions, but no group has played through one yet.
- **Other servers.** It has only been tested with Leyline, on the same machine. Servers that use Warden will disconnect you, because wrathblood can't answer it.
- **The films on the login screen and after some raids.** They are videos, and nothing here can read them.
- **A few rarely used Lua functions.**

## Contributing

[AGENTS.md](AGENTS.md) has the rules and [docs/DESIGN.md](docs/DESIGN.md) explains how it works. Run `tools/check` before you send something. Some of it needs a game client and Leyline, and is skipped without them.

## Licence

MIT or Apache-2.0, as you like. [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) lists what comes from others.
