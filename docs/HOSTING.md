# Running agents

Run `wrathblood setup` once, so that every command knows the game's files and the server. For agents also give it a server's `mmaps` folder: without it characters can't walk by themselves. On a machine without a screen, `tools/build agents` builds only what agents need, and `setup` takes flags:

```sh
wrathblood setup --game ~/wow --server 127.0.0.1:3725 --mmaps ~/server/mmaps
```

`WOW_DATA`, `WOW_LOCALE`, `WOW_NAV_MMAPS`, `WOW_MODS` and `WOW_SERVER_MODS` go before what `setup` has kept.

## One character

```sh
export WOW_AGENT_TOKEN=$(openssl rand -hex 24)
MY_PASSWORD=.. wrathblood agent --account me --password-env MY_PASSWORD \
    --character Alice --enter-world --agent-port 17950
```

It ends when its session ends. The flags are those of WrathPlus's client. The port answers `/status`, `/lua`, `/events`, `/nearby`, `/quests`, `/files` and `/lua/search` as WrathPlus does. `/screenshot` and `/stream` work while [`wrathblood watch`](CAMERAS.md) runs, and answer 501 without it.

Passwords come from a variable, a file or standard input. They are never arguments, because everyone on a machine can read those.

## Many characters

```sh
ulimit -n 8192    # each session needs a few open files, more than a Mac allows at first
ALICE_PASSWORD=.. wrathblood host --roster roster.json
```

```json
{ "sessions": [
    { "name": "alice", "account": "ALICE", "password_env": "ALICE_PASSWORD", "character": "Alice" },
    { "name": "bob", "account": "BOB", "password_file": "/secure/bob", "token_file": "/secure/bob.token", "port": 7002 } ] }
```

- **Ports:** each session has its own, and is also at `/s/<name>/..` of the host's port, 17980. All of them are on 127.0.0.1 only.
- **Coming and going:** `GET /sessions` lists them, `POST /sessions` starts another, `DELETE /sessions/<name>` ends one.
- **Tokens:** at the host's port `WOW_AGENT_TOKEN` opens everything, and a session's own token only that session. A session's own port takes only its own token.
- **Characters:** a session with a `character` goes into the world by itself, also after a crash or when the server refused it. One without waits at the character screen.
- **Scripts:** an agent's modules are in `sessions/<name>/Agent/scripts` under `--home`. One called `autoexec` runs whenever its character comes into the world.
- **Reflexes:** WrathPlus's library runs from the login on. It fights back, and walks back to the body after a death. `"asleep": true` leaves a session without Lua until somebody asks for it, which is cheaper.
- **Interface:** `"interface": true` loads the game's own windows and addons. That takes about 19 MB more for each session.
- **Crashes:** sessions are spread over processes, 250 in each, or 20 with the interface. When a process crashes or hangs, the host starts it again and its sessions log back in with the same ports and tokens. What their Lua kept in memory is lost.
- **Recordings:** `--record DIR` keeps each session in a file that `wrathblood watch` can play. **They hold all chat, whispers and letters included, and the names of everyone near.**
