# wrathblood

A World of Warcraft 3.3.5a client written in [Blood](https://blood-lang.org), for people and for AI agents. It's a port of [WrathPlus](https://github.com/artivus-labs/wrathplus), built to use very little CPU and memory, so that one machine can run a lot of clients.

**This is an alpha.** You can log in, quest, fight, trade and chat, with the game's own interface and your addons. A lot is still missing or barely tested: see [What's missing](#whats-missing).

## Performance

Ten characters questing by themselves, on the same server with the same script:

| | WrathPlus | wrathblood |
|---|---:|---:|
| CPU, no pictures | 62%* | 2% |
| CPU, 640x360 at 5 fps | 228% | 25% |
| CPU, 1280x720 at 30 fps | 790% | 133% |
| Memory, no pictures | 25 GB* | 0.2 GB |
| Memory, with pictures | 25 GB | 2.7 GB |

100% is one full CPU core. *WrathPlus can't turn drawing off, so this is its smallest picture, 64x64 once a second.

Without pictures, wrathblood ran 1,000 characters on 2 cores and 1.7 GB, and 2,000 on 5 cores and 4 GB.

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

Addons go into `~/.wrathblood/AddOns`. Your settings are kept in `~/.wrathblood` too.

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
- **Server names.** Type a server's address in numbers. Names aren't looked up yet.
- **Tickets to game masters,** and some thirty rarely used Lua functions.
- **Speech bubbles,** the intro films, and walking around on a moving ship.

## Contributing

[AGENTS.md](AGENTS.md) has the rules and [docs/DESIGN.md](docs/DESIGN.md) explains how it works. Run `tools/check` before you send something. Some of it needs a game client and Leyline, and is skipped without them.

## Licence

MIT or Apache-2.0, as you like. [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) lists what comes from others.
