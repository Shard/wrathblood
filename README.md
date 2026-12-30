# wrathblood

A World of Warcraft 3.3.5a (build 12340) client in [Blood](https://blood-lang.org), ported from [WrathPlus](https://github.com/artivus-labs/wrathplus). WrathPlus runs one process for each client. wrathblood runs thousands in one, without a window.

**It is early.** A character logs in, walks, fights and does quests, and an agent plays it with Lua through the same control port as in WrathPlus. So far it has met fake realms and one real 3.3.5a server, all on the same machine.

## Try it

You need Blood 0.0.26 and a Mac. Linux is untested.

```sh
blood build wrathblood.main -o out/wrathblood

out/wrathblood realm                                          # a fake realm on 127.0.0.1, until Ctrl-C
out/wrathblood bench --sessions 2000                          # in another terminal
WRATHBLOOD_PASSWORD=bench out/wrathblood one --account me     # one session that says what happens to it
```

- **`realm`** takes any account with the password `BENCH`. When it stops, it lists everything its clients did wrong.
- **`bench`** prints one line of JSON: who got into the world, why the others didn't, and what it all cost. It refuses any address that isn't this machine.
- **`one`** can log in to any server you name with `--server`, by IP address. Only use servers you run or may use this way.
- Passwords come from an environment variable, or also from a file for all but `bench`. They are never arguments, because everyone on a machine can read those.

`--help` after each command lists its options.

## Let agents play

You need the `Data` folder of a 3.3.5a client. For routes you also need the `mmaps` folder of a server: without it characters can't walk by themselves.

```sh
export WOW_DATA=~/wow/Data WOW_NAV_MMAPS=~/server/mmaps
export WOW_AGENT_TOKEN=$(openssl rand -hex 24)

# One character. It ends when its session ends.
MY_PASSWORD=.. out/wrathblood play --server 127.0.0.1:3724 --account me --password-env MY_PASSWORD \
    --agent-port 17950 --character Alice --enter-world

# Many, behind one port. Each session needs a few open files, more than a Mac allows at first.
ulimit -n 8192
ALICE_PASSWORD=.. out/wrathblood host --server 127.0.0.1:3724 --port 17980 --roster roster.json
```

**`play`** takes the flags of WrathPlus's client, so WrathPlus's tools for agents can start it: set `WRATHPLUS_CLIENT` to the program. The port answers `/status`, `/lua`, `/events`, `/nearby`, `/quests`, `/files` and `/lua/search` as WrathPlus does. `/screenshot` and `/stream` work while [wrathblood-cameras](docs/CAMERAS.md) runs, and say 501 without it.

**`host`** reads a roster without secrets in it:

```json
{ "sessions": [
    { "name": "alice", "account": "ALICE", "password_env": "ALICE_PASSWORD", "character": "Alice" },
    { "name": "bob", "account": "BOB", "password_file": "/secure/bob", "token_file": "/secure/bob.token", "port": 7002 } ] }
```

- Each session has a port of its own, and `/s/<name>/..` at the host's port. All ports are on 127.0.0.1 only.
- `GET /sessions` lists them, `POST /sessions` starts another, and `DELETE /sessions/<name>` ends one. These take the token in `WOW_AGENT_TOKEN`, which also opens every session. Each session's own token opens only that one.
- An agent's modules are in `sessions/<name>/Agent/scripts` under `--home`. One called `autoexec` runs whenever its character comes into the world.
- Sessions are spread over processes, 250 in each. When a process crashes, the host starts it again and its sessions log back in, with the same ports and tokens. What their Lua kept in memory is lost.

## Watch them

`wrathblood-cameras` shows any running client, or many in one picture, in a window, as pictures or as live streams. It may come and go while they play.

```sh
tools/gfx-fetch                                               # once: the graphics library
blood build cameras.main -o out/wrathblood-cameras
out/wrathblood-cameras --look alice --window
```

[docs/CAMERAS.md](docs/CAMERAS.md) has the rest. `--record` of `play` and `host` keeps a session to look at later. **A recording holds all chat, whispers and letters included, and the names of everyone near.**

## What a session costs

30 units in view, 4 packets a second for each session, one thread, all sessions in the world with no packet misread:

| Sessions | All in the world after | Processor time to get there | Processor, once there | Memory of the process |
|---|---|---|---|---|
| 500 | 0.07 s | 0.06 s | 0.008 of a core | 18 MiB |
| 2,000 | 0.28 s | 0.26 s | 0.034 of a core | 59 MiB |
| 5,000 | 0.79 s | 0.72 s | 0.085 of a core | 141 MiB |

With nothing in view and hardly a packet, 5,000 sessions take 0.003 of a core and 45 MiB. One more session adds 28 KiB with 30 units in view, or 8 KiB with none.

These are the middle values of three runs of `tools/measure 10` on an M5 Ultra that was busy with other work, with the realm in a process of its own. Memory is resident memory. Socket buffers in the kernel are not in it.

Some things make these numbers look good:

- The fake realm sends to all clients in the same moment, so one wake-up serves many sessions. Against another fake realm, where every connection keeps its own time, 2,000 sessions took 0.044 to 0.064 of a core.
- Half of the packets are monster moves. A session counts them but doesn't read them yet.
- Most of what a real client keeps is still missing: items, spells, quests, chat.

What costs most is reading a socket, not what is in the packet. Two packets that arrive together cost about half of what they cost apart.

A session that is played costs more than these, which only watch. In `host`, a process begins at about 95 MB for the game's tables. Each played session adds about 50 KB with 30 units in view, and 240 KB more once an agent uses its Lua, most of it for WrathPlus's library. 250 sessions took 0.018 of a core, and 0.07 with Lua, whose frames run ten times a second.

For comparison, the same load with WrathPlus's own protocol code, in a small test program without a window that has one thread for each session: 2,000 sessions took 2.0 and 2.3 cores in two runs, and 231 MiB. It keeps no list of objects, but reads more kinds of packets. It wasn't built for many sessions, so this says little about Rust and Blood.

WrathPlus itself was measured on a real realm, with one new character that plays by itself up to level 3 with WrathPlus's Lua library, and nothing drawn (`tools/play-realm`): 0.67 to 0.72 of a core and 1,840 to 1,920 MiB. The same in `wrathblood play` took 0.004 to 0.005 of a core and 83 to 89 MiB, nearly all of that the game's tables. It got 14 to 19 packets a second and sent 2 to 4. Five characters in one process of `host` took 0.015 to 0.017 of a core and 93 to 100 MiB after ten minutes, all together. After five minutes they took 2 to 4 MiB more than one character. Lua takes 0.3 to 0.6 MiB for each. The driver asks each client for its character's state once a second, which is in these numbers.

## Work on it

- [AGENTS.md](AGENTS.md) has the rules, [docs/DESIGN.md](docs/DESIGN.md) the design.
- `tools/gfx-fetch` brings the graphics library that the viewer and the cameras need. Run it once in a fresh copy; `tools/check` does so by itself. The client doesn't need it.
- `tools/check` runs everything there is to check, in less than a minute. If you have a second fake realm to test against, name it in `FAKEREALM`: the script says what it must do.
- `tools/measure 10` makes the table above again, in about three minutes.
- `tools/play-realm` lets new characters play by themselves on a real realm on this machine, with WrathPlus's own Lua library, up to level 3 and back from the dead, and then five at once for ten minutes. `tools/play-realm --help` says what it needs. Without `WB_REALM` it does nothing. With `--client` it plays the same with WrathPlus.

## What is missing

- Swimming, flying by oneself, ships and vehicles.
- Some of the functions that Lua can call in WrathPlus. One that is missing says so.
- Server names. Addresses must be numbers, because looking a name up would hold up every session of a thread.

## Licence

MIT or Apache-2.0, as you like. [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md) says what comes from others.
