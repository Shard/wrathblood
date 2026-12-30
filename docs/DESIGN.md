# Design

WrathPlus runs one process per client. Each one draws every frame and loads the whole interface, even without a window. wrathblood runs many clients in one process, and a client without a window draws nothing.

## Packages

| Package | What it does | Pure |
|---|---|---|
| `srp` | SRP6 login maths, both halves, and the header cipher | yes |
| `wire` | Every byte that crosses the network: framing, packed GUIDs, logon and character screen | yes |
| `fields` | Descriptor indexes and word counts | yes |
| `proto` | Decoders and encoders, one file per family of packets | yes |
| `motion` | Movement as functions of time: walking, falling, swimming, paths | yes |
| `world` | What one session knows: objects, and later items, spells and groups | yes |
| `session` | The life of one client as a state machine: bytes and time in, bytes out | yes |
| `realm` | A scripted fake realm that checks what clients send | yes |
| `shard` | Sockets, timers and threads: many sessions on one worker | no |
| `archive` | The client's MPQ archives and their patch order | files |
| `gamedata` | Read-only game tables, shared by every session | yes |
| `play` | What a character has and does: bags, spells, quests, groups, talk | yes |
| `game` | One played character: packets to `play`, the server's orders, walking, and what happened as news | yes |
| `agentapi` | The functions an agent's Lua calls, and the events it hears | yes |
| `ground` | Heights, water, areas and solid surfaces, shared by every session | yes |
| `nav` | Routes over the server's navigation mesh, with Detour | files, C++ |
| `luavm` | Lua 5.1 for agents, with limits | C |
| `port` | The control port that agents speak, as in WrathPlus, and the relay before many processes | yes |
| `wp` | WrathPlus's Lua library for agents, word for word | yes |
| `models`, `gfx`, `scene`, `viewer` | Drawing. No headless program depends on these | C |
| `ui` | The game's own interface of one session: widgets, layout, text, XML, addons, mouse and keys, with the Lua that Blizzard wrote for it | yes |
| `paint` | Draws that interface: pictures, letters, portraits, the minimap and the pointer | C |
| `view` | What one session sees, as messages for a camera, and the smooth movement in between | yes |
| `record` | Packet recordings and playing them, and the socket at which a host lets cameras in | no |
| `feed` | Pictures on their way out: JPEG, PNG, MJPEG streams and plain frames | no |
| `cameras` | The program that draws clients, places and recordings. No headless program depends on it | C |
| `wrathblood` | The program | no |
| `desktop` | The program with a window, for playing by hand. No headless program depends on it | C |

## Who owns what

- **A shard** is one thread. It owns its poller, its sockets, one read buffer, one inflate buffer and one output record, and its sessions. Sessions never move between shards.
- **A session** is one struct. It never sees a socket or a clock. It keeps its cipher state, an unfinished packet only while there is one, its world and its next deadline.
- **Game data** is loaded once and lent to sessions as borrowed slices.
- There is no thread, channel, frame or tick per session.

## One turn of a shard

1. Wait until a socket is ready or the earliest deadline is due.
2. Read the clock once.
3. Read each ready socket once into the shared buffer and give the bytes to its session.
4. Run the timer of each session that is due.
5. Send each session's output once. What the socket doesn't take waits in that session's own buffer, up to a limit; past it, the session is dropped.

A session that plays has a listener, `session.Ear`, which hears each packet after `world` and gets one turn after each round. `game.Crew` is that listener for a whole shard. Sessions without one, as `bench` runs them, pay nothing for it. Whoever gives orders, a Lua function or the host, borrows a character between two turns with `Crew.lend`. What needs files or time, such as a route, leaves the shard as a wish and comes back as an answer.

An idle session wakes only for server data and its ping every 30 seconds. One limiter for the whole host paces new connections.

## The program

`play` and a worker of `host` run the same turn (`src/wrathblood/engine.blood`), for one session or some hundred. It waits once for everything: the game's sockets, the ports' sockets, the earliest deadline, and routes.

- **Two threads.** One serves all sessions. The other has the navigation maps, once for the process, and finds routes. Each session has one question there at a time, so nobody waits long for one that asks without end.
- **Lua runs on the thread of all sessions**, so every run has a limit in instructions. A session whose handlers use theirs up gets half as many turns each time, down to one in ten seconds, and gets them back when it behaves. Its Lua state is made when somebody first uses it, and anew at each login.
- **The host plays nobody.** It starts workers, remembers who each session is, and passes requests on by session name (`port/relay.blood`). It reads no game data and takes 6 MB, so little can go wrong in it.
- **Host and workers talk in lines of JSON** over a connection on 127.0.0.1 that each worker opens, with a key made for that worker. Passwords go this way and not through arguments or files. When the connection ends, a worker logs its sessions out and ends too, so none is left behind.
- **A worker that ends** starts again after a second, then after two, up to a minute. The third time in a row its sessions are divided between two workers. So one session that always crashes is soon alone.

## Ways to use a client

The same parts serve all of these, and each pays only for what it uses.

| Use | What runs |
|---|---|
| Agents, by the hundred | `wrathblood host`: no pictures, no interface |
| Playing by hand | `wrathblood-desktop`: one session, drawn in the same process on every frame, with the game's own interface |
| Watching or streaming agents | `wrathblood-cameras` beside a host |
| Recording agents | A packet recording, which is small and needs no graphics card, drawn later from any angle. Or a camera's pictures, piped into an encoder |
| Watching a fight between players | A camera on the players that are ours, or on a character of its own that stands there |

We offer simple outputs and leave the rest to the programs that use them. No video encoder, no overlays, no accounts for streaming sites.

## The interface

Whoever plays by hand has Blizzard's own windows. Their Lua and XML, the pictures and the fonts are read from his install, and his addons from `AddOns` in his folder. What we have written is what lies under them: widgets, events and some 2,500 functions and methods. `wrathblood-desktop` draws it, and `wrathblood play --interface` runs the same without a picture, for agents that want an addon and for tests.

- **Who has none pays nothing.** The interface of a session is a list that is empty for agents. They keep the light frames of `luavm`, and nobody looks for events that only windows wait for.
- **What comes from files is there once** (`ui.Stock`): the files read, their Lua compiled into the image that all Lua states share, the fonts, and how large each picture is. An XML handler becomes a function only when it first runs. A second session with an interface adds about 12 MB and 40 ms.
- **Nothing in `ui` calls Lua.** A function that wants a handler to run writes that down, and a loop in `luavm` runs what is written before the Lua line after the call goes on. So `f:Hide()` has run every `OnHide` when it returns, as in the game, and no handler can change something that is just being walked. When a handler has ended, everything is looked up again.
- **The game's functions are those of the agents** (`agentapi`), so a fix helps both. The files called `front_*` have what only windows need. Windows hear of most things because somebody compares them with the last look, ten times a second: that way nothing has to know who listens.
- **It is drawn into a layer that stays.** A picture in which nothing of it changes costs one call. Else only what changed is made anew (`paint`).
- **A bad addon harms only itself.** Each handler has a budget. An error ends that call alone, as in the game. A handler that never ends is switched off the third time, and an addon that fills Lua's memory is switched off and the interface loads again without it. Both tell the player its name.
- **What isn't there says so.** A function that we haven't written raises an error with the reason (`agentapi/absent.blood`), and a test compares the events that Blizzard's files wait for with those we send and has a list of the rest with reasons (`agentapi/notes_names_tests.blood`).
- **What the player sets is kept** as the game does it, under `WTF` in his folder: settings, key bindings, macros, the chat windows and what addons save.

## Cameras

Agents' clients never draw. Their pictures come from a program of their own, `wrathblood-cameras`, that draws what a client sees only while somebody watches. [CAMERAS.md](CAMERAS.md) says how to use it.

- **One program, any number of cameras.** It opens the graphics card once and loads land, models and textures once for all of its cameras. A camera has a size, a frame rate and something to look at. Adding one near another costs little more than its draws. One thread draws. Others read files, play recordings and send pictures out.
- **What a camera can look at:** one client, from behind it or from its eyes; a place, seen through whichever clients are near it; a recording; or a wall of many small views in one picture. It can change from one to another while it runs.
- **Workers let cameras in.** Each worker listens at a socket in a folder that only its user may open (`record.Doorway`), and the cameras look there once a second. Either side may come and go. Two workers may have clients of the same name: the cameras give the second another one and tell its worker.
- **A client that nobody watches pays one look at an empty list for each packet.** For a watched one its worker sends a short message ten times a second: who is in view, where they are, how they move, what they wear and cast, and only what is new (`view.Writer`). The cameras move everyone smoothly in between (`view.View`), so their frame rate doesn't depend on the client.
- **Where pictures go:** a window, a PNG or JPEG, a live MJPEG stream, or plain frames on a pipe for ffmpeg and the like. The streams answer as WrathPlus's do (`stream.rs`, `stream_port.rs`). `GET /screenshot` and `GET /stream` on a client's control port lead there, and say 501 while no cameras run.
- **A client's own token opens only its own picture.** It opens the stream under its name while that camera shows this client. When the camera hops to another one, whoever came with that token is sent away before the first picture of the other.
- **Recordings are drawn the same way.** A recording replays through the same session code and sends the same messages, so a camera can't tell it from a client that is playing. Bodies in it move by the recording's own clock. Land, water and sky go by the one of the program, so all views share them.
- **A camera sees what a server sends.** That is only what is near one of our characters. A free camera far from all of them shows an empty land.
- **The cameras can crash without harm.** They are another process, so the clients play on.

For the code this means: nothing in `scene` or `viewer` may assume one camera, one size or one session. Art and land are lent to cameras, like game data to sessions. What a camera needs to know about a session is a plain value that fits in a message.

## When something goes wrong

1. Code avoids traps: see the rules in [AGENTS.md](../AGENTS.md).
2. Many worker processes, each with a few hundred sessions, so a trap costs one worker. A supervisor starts it again.
3. When agents bring their own Lua, sessions also run behind a trap firewall inside the worker.

Step 3 is not built yet. Until then a trap in a function that Lua calls ends its worker, and the worker's other sessions have to log in again.
