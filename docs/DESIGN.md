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
| `shard` | Sockets, timers and threads: many sessions on one worker | no |
| `archive` | The client's MPQ archives and their patch order | files |
| `mods` | Packs what mods bring for clients into one more archive, and keeps what servers sent of theirs | files |
| `gamedata` | Read-only game tables, shared by every session | yes |
| `play` | What a character has and does: bags, spells, quests, groups, talk | yes |
| `game` | One played character: packets to `play`, the server's orders, walking, and what happened as news | yes |
| `modkit`, `modset` | What mods' own code for the client is written against, and the list of such mods in this build, which is empty unless `tools/build --mods` made it | yes |
| `agentapi` | The functions an agent's Lua calls, and the events it hears | yes |
| `ground` | Heights, water, areas and solid surfaces, shared by every session | yes |
| `nav` | Routes over the server's navigation mesh, with Detour | files, C++ |
| `luavm` | Lua 5.1 for agents, with limits | C |
| `port` | The control port that agents speak, as in WrathPlus, and the relay before many processes | yes |
| `wp` | WrathPlus's Lua library for agents, word for word but for the FIXES in tools/gen-wp.py | yes |
| `models` | The game's models and pictures, poses, names for bones, and the animations that mods add | yes |
| `gltf` | Bodies for Blender, and animations back from it | yes |
| `gfx`, `scene`, `viewer` | Drawing. No headless program depends on these | C |
| `ui` | The game's own interface of one session: widgets, layout, text, XML, addons, mouse and keys, with the Lua that Blizzard wrote for it | yes |
| `paint` | Draws that interface: pictures, letters, portraits, the minimap and the pointer | C |
| `sound` | What the window program plays: the game's kits of sounds, who hears how much of them, the mixer, WAV and MP3, and the speaker. No headless program depends on it | C |
| `pads` | Game pads: what the system tells of them, and which of several counts. Only `desktop` depends on it, and the system's framework is loaded when a window opens | C |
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
- There is no thread, channel or picture per session, and no tick for one without Lua.

## What a server can't do

A client talks to servers that somebody else runs, and one bad server must not harm the sessions on others.

- **Fill the memory.** One packet may be 8 MiB, and a server could begin one for every session. All sessions of a shard together may hold 64 MiB of unfinished packets, and 1 GiB of what they see (`shard.Config.max_unfinished`, `max_objects_bytes`). One session sees at most 8,192 objects. When a limit is passed, the session that holds the most loses its connection and logs in again.
- **Fill one place of the index.** Objects are found by their GUID through a hash, and the server chooses the GUIDs. Each session's hash starts from 16 secret random bytes, so nobody can choose GUIDs that all fall on the same place and make every lookup slow (`world.Objects.keyed`).
- **Put a file where it doesn't belong.** A leyline may send files of its mods to a window, if its player allows that and says yes. A list with one name that could lead out of its folder is refused whole (`src/wire/parcels.blood`), every file is checked by its SHA-256, and the new state takes the old one's place at once or not at all (`src/mods/fetched.blood`). Nothing of it is run but addons. Only the window has the thread for it (`src/wrathblood/courier.blood`): agents and hosts never tell a server that they could take files.
- **Waste our time with small packets.** Some packets hold many others, packed: one KB can unpack to 350,000 empty ones. Such a packet may have 1,024 in it and 64 KiB unpacked (`src/proto/moves_packed.blood`), and of a path we keep 1,000 points. Servers send a few dozen. In a trial, a server that did its worst took a third of a core this way and held other sessions up for 22 ms.

## One turn of a shard

1. Wait until a socket is ready or the earliest deadline is due.
2. Read the clock once.
3. Read each ready socket once into the shared buffer and give the bytes to its session.
4. Run the timer of each session that is due.
5. Send each session's output once. What the socket doesn't take waits in that session's own buffer, up to a limit; past it, the session is dropped.

A session that plays has a listener, `session.Ear`, which hears each packet after `world` and gets one turn after each round. `game.Crew` is that listener for a whole shard. Sessions without one pay nothing for it. Whoever gives orders, a Lua function or the host, borrows a character between two turns with `Crew.lend`. What needs files or time, such as a route, leaves the shard as a wish and comes back as an answer.

**The area under a character's feet** comes from the client's own maps and not from the server, which says it only at login. `game/chart.blood` reads the areas and the roofs of one tile, 1 to 40 KB, on the thread that finds routes, and all sessions of the process share it. For that the client's archives are open, which takes about 35 MB, and they are closed when nobody has needed them for a minute. Between two maps a character keeps its own data, so nobody asks for its level and hears 0.

An idle session wakes only for server data and its ping every 30 seconds. One limiter for the whole host paces new connections.

## The program

`agent` and a worker of `host` run the same turn (`src/wrathblood/engine.blood`), for one session or some hundred. It waits once for everything: the game's sockets, the ports' sockets, the earliest deadline, and routes.

- **Two threads.** One serves all sessions. The other has the navigation maps, once for the process, and finds routes. Each session has one question there at a time, so nobody waits long for one that asks without end.
- **Lua runs on the thread of all sessions**, so every run has a limit in instructions, and so have all handlers of one tick together. What takes longer than 20 ms is followed by a rest four times as long, 10 seconds at most, in which the other sessions have the thread. A session whose handlers use their limit up gets half as many turns each time, down to one in ten seconds, and gets them back when it behaves.
- **WrathPlus's library is awake from the login on**, since it is what defends a character, releases it when it dies and walks back to its body. `"asleep": true` in the roster leaves a session without Lua until somebody asks for it. The Lua state is made anew at each login. It has ten ticks a second, and two while nothing happens to its character and nobody asks.
- **Requests take turns.** A client may send many ahead on one connection. Each session answers one, and then it is the next one's turn.
- **The host plays nobody.** It starts workers, remembers who each session is, and passes requests on by session name (`port/relay.blood`). It reads no game data and takes 6 MB, so little can go wrong in it. When 256 KB of an answer wait for a client who doesn't read, it stops taking more of that answer from the worker.
- **Host and workers talk in lines of JSON** over a connection on 127.0.0.1 that each worker opens, with a key made for that worker. Passwords go this way and not through arguments or files. When the connection ends, a worker logs its sessions out and ends too, so none is left behind.
- **A worker that ends** starts again after a second, then after two, up to a minute. The third time within an hour its sessions are divided between two workers. So one session that always crashes is soon alone.
- **A worker that hangs** is noticed because each says every five seconds that it is alive. After 30 seconds of silence its sessions are shown as in trouble, and after 60 it is killed and starts again.
- **Sessions with the game's own interface** have workers of their own, 20 in each, because they need far more memory.
- **A session that the realm refuses**, or whose character isn't there, tries again by itself, and `GET /sessions` says why it isn't in the world.

## Ways to use a client

The same parts serve all of these, and each pays only for what it uses.

| Use | What runs |
|---|---|
| Agents, by the hundred | `wrathblood host`: no pictures, no interface |
| Playing by hand | `wrathblood play`: one session, drawn in the same process on every frame, with the game's own interface |
| Watching or streaming agents | `wrathblood watch` beside a host |
| Recording agents | A packet recording, which is small and needs no graphics card, drawn later from any angle. Or a camera's pictures, piped into an encoder |
| Watching a fight between players | A camera on the players that are ours, or on a character of its own that stands there |

People start one program, `wrathblood`. Its `play` and `watch` go on as wrathblood-desktop and wrathblood-cameras from the same folder, because those two contain the graphics library and a machine that only runs agents doesn't need it.

We offer simple outputs and leave the rest to the programs that use them. No video encoder, no overlays, no accounts for streaming sites.

## Many agents in one place

WrathPlus's library asks for everybody in view several times in each tenth of a second. Where a hundred characters stand together, that was two thirds of all processor time.

- **A unit is described once.** Its fields stand in a row outside of Lua's tables, and each table that `AgentNearby` gives leans on it (`luavm/rows.blood`, `agentapi/agents_kept.blood`). A table gets fields of its own when somebody writes to it or walks through it, so Lua's code can't tell the difference. Those fields count for the state's memory like all others. A row is made anew only when something in it has changed. They go when nobody has asked for three seconds.
- **No round of ticks holds the others up.** After 10 ms of ticks a worker looks at its sockets and answers questions, and then goes on with whoever has waited longest (`TICKS_MS` in `wrathblood/engine.blood`). Where the questions take longer than that, ticks get twice their time: whoever asks without end can't keep the characters from defending themselves.

With 1,000 characters that play by themselves in the eight starting areas, some 140 units in view of each, four workers use 60 % of a core each and answer in 15 ms, 42 at the 95th percentile (31 December 2026).

## The interface

Whoever plays by hand has Blizzard's own windows. Their Lua and XML, the pictures and the fonts are read from his install, and his addons from `AddOns` in his folder. What we have written is what lies under them: widgets, events and some 2,500 functions and methods. `wrathblood-desktop` draws it, and `wrathblood agent --interface` runs the same without a picture, for agents that want an addon and for tests.

- **Who has none pays little.** The interface of a session is a list that is empty for agents. They keep the light frames of `luavm`, and nobody looks for events that only windows wait for.
- **An agent's code finds the same names without it.** A session without windows has most of their functions too, the client's texts, and a small stand-in for each window that agents ask about: `StaticPopup1:IsShown()` says whether that question would be open, and nothing is drawn (`agentapi/stand_ins.blood`). That is 8 KB of Lua for a session and 6 to 8 MB for a process.
- **What comes from files is there once** (`ui.Stock`): the files read, their Lua compiled into the image that all Lua states share, the fonts, and how large each picture is. An XML handler becomes a function only when it first runs. Twenty sessions in one process take 19 MB each beyond the first.
- **Nothing in `ui` calls Lua.** A function that wants a handler to run writes that down, and a loop in `luavm` runs what is written before the Lua line after the call goes on. So `f:Hide()` has run every `OnHide` when it returns, as in the game, and no handler can change something that is just being walked. When a handler has ended, everything is looked up again.
- **The game's functions are those of the agents** (`agentapi`), so a fix helps both. The files called `front_*` have what only windows need. Windows hear of most things because somebody compares them with the last look, ten times a second: that way nothing has to know who listens.
- **It is drawn into a layer that stays.** A picture in which nothing of it changes costs one call. Else only what changed is made anew (`paint`).
- **A bad addon harms only itself.** Each handler has a budget. An error ends that call alone, as in the game. A handler that never ends is switched off the third time, and an addon that fills Lua's memory is switched off and the interface loads again without it. Both tell the player its name.
- **An addon can't cast or aim for the player.** The game keeps that for its own windows, for macros, and for the buttons that addons make from its templates, and so do we (`GUARDED` in `src/agentapi/names.blood`). It counts whether a function of an addon is running, not what an addon has touched, and what the game forbids only in a fight or without a key pressed is allowed. An agent's own Lua may do all of it.
- **What isn't there says so.** A function that we haven't written raises an error with the reason (`agentapi/absent.blood`), and a test compares the events that Blizzard's files wait for with those we send and has a list of the rest with reasons (`agentapi/notes_names_tests.blood`).
- **A flight over the land** (`desktop/film.blood`), such as the one a new character sees first, is over at once where nobody looks on. A window flies it through the world as it is: only the eye is elsewhere, and the land is fetched round that eye as well as round the character.
- **What the player sets is kept** as the game does it, under `WTF` in his folder: settings, key bindings, macros, the chat windows and what addons save. All but the last also go to the server, as in the game, so they follow him to another machine. What is newer counts, and the other stays beside it as `.old` (`wrathblood/drawer.blood`). Only for somebody in a window.

**The login and character screens** are a second interface, Blizzard's `GlueXML`, and only the window program has it (`agentapi/screens*.blood`, `wrathblood/screens.blood`, `desktop/screens*.blood`).

- **Two interfaces, one session.** Each has its stock, its names and its image, read once: the screens' first, in a quarter of a second, and the world's on another thread while somebody types. A session's Lua belongs to one of them, and what runs it must get that one. On the way from one to the other the old state is closed and its memory given back.
- **The session stays in its place.** `Shard.begin` puts a new login where the last one ended, with the same port. `Login.idle` waits at the login screen, and `Login.lists` stops at the list of realms when nobody has chosen yet.
- **The screens tell nothing by themselves.** They look at the session once for each picture and make events of what changed since: the words while it connects, each reason for a refusal, the place in line. What they want of the program they write down (`ScreenAsk`), and the password is only there.
- **The world's news waits** until the character is there and his own interface has come up, so that no event is lost and none comes too early. Until then the picture is the loading screen, a frame of Lua in both interfaces.

**The options for video** are settings of the interface like all others (`agentapi/front_video.blood`), and `desktop/video.blood` does what they say. Most count at once; when textures change, the land is loaded anew behind the one that shows. Their defaults are how the world looks without any option, which is finer than the game's own. Real shadows (`scene/sun.blood`) are one map seen from the sun, off by default. Only a painter that is told `shadows` has the shaders for them, so cameras pay nothing.

## Sound

Only the window program has sound (`src/sound`, `src/desktop/ears.blood`). For all others `PlaySound` is written down and forgotten.

- **Who decides and who mixes are two threads.** The one that draws decides which file of a kit plays, how loud it is and who gives way when too many want to (`Sounds`). It only writes orders down. A second thread mixes them, 256 frames at a time, and a third reads and unpacks files. None waits for another.
- **The mixer is a pure function** of its orders: no clock, no file, no device. So tests hear exactly what a speaker would get, and `--sound-file` writes it into a WAV file.
- **The speaker's own thread only copies** from a ring that nobody locks. 16 ms lie ready in it. If the speaker ever has to wait, more is kept ready from then on. When it goes away or the system chooses another one, that one is opened; without any the clock goes on, and sounds end as if somebody had heard them.
- **Short sounds stay in memory**, up to 24 MB, and the ones not heard for longest go first. Whatever is longer than 20 seconds is read half a second at a time.
- **What the world sounds like is gathered where it is drawn.** `scene.Cast` knows which marks its animations pass (a foot comes down, a sword goes through the air) and which sounds its spells name, and `scene.World` what hums and what one treads on. Both gather it only when asked (`listens`), so cameras and tests pay nothing. `src/desktop/ears_world.blood` says when, and `src/sound` (`lore`, `mood`, `people`, `blows`, `near`) which of the game's 12,941 kits. It costs a picture 25 microseconds in Northshire and 42 in Stormwind.
- **A sound that goes round needs somebody who ends it.** A kit's own loop counts only for a caller who promises that (`Play.kept`): a cast, a channel, an aura, what hums in the world. For all others it sounds once. 282 spells that nobody channels have a loop for their cast, and a dragon's breath would never stop.
- **Where a file jumps, the mixer bends it back** over 5 ms, because a jump is a click. 5,791 of the game's 20,554 files begin or end away from silence, and 106 of the 755 that go round don't fit themselves.
- **No device is opened for a hidden window**, with `--mute` or with `--sound-file`.
- **WAV is read in Blood, MP3 by the system** (`src/sound/native`), and on Linux by minimp3, which is built in.
- **On Linux the window, the speaker and gamepads are SDL 3's**, loaded when the first of them is opened. Programs without a window don't load it, and nothing is linked against it. Without it `play` says what to install.

## Cameras

Agents' clients never draw. Their pictures come from `wrathblood watch`, which draws what a client sees only while somebody watches. [CAMERAS.md](CAMERAS.md) says how to use it.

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
