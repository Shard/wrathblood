# Plan

What gets built, in what order, and how each step is proven. Facts and measurements are in [DESIGN.md](DESIGN.md) and the README.

| | Step | Proven by |
|---|---|---|
| 1 | Many clients in one process log in and stand in the world | Thousands of sessions at once, and a login on a real server |
| 2 | They move: walking, falling, swimming, server orders, map changes, reconnecting | The realm checks every packet; a real realm accepts the walk |
| 3 | Agents connect: the control port, Lua with limits, events | WrathPlus's own MCP server works against it unchanged |
| 4 | Game data shared by all sessions: tables, ground, water, areas | The same answers as WrathPlus on a real install |
| 5 | Routes over the navigation mesh | The same routes as WrathPlus; long walks on a real realm |
| 6 | Agents play: quests, fights, loot, vendors, groups | WrathPlus's agent library runs unchanged and finishes quests |
| 7 | Many at once: worker processes, a supervisor, long runs | Hundreds of playing agents for hours, with memory and CPU measured against WrathPlus |
| 8 | Pictures: screenshots, then a window with a free camera | Side by side with WrathPlus from the same camera |
| 9 | Cameras: one or more live views of any running clients, recordings drawn later, plain frames for other programs ([design](DESIGN.md#cameras)) | Eight cameras on a full host of playing clients, whose own memory and CPU don't change |
| 10 | Playing by hand: the game's own interface, keyboard and mouse | Every stock window where WrathPlus has it, and a person who plays a level with it |

The order is what depends on what. Steps are built side by side where they don't.

## Where it stands on 31 December 2026

"The realm" is a leyline on the same machine, the only real server so far.

| | State | Still to prove or do |
|---|---|---|
| 1 | Done. 2,000 characters played at once on the realm | |
| 2 | Done, also in the air, in vehicles and on ships, whose decks one walks about on while they sail | |
| 3 | Done. WrathPlus's MCP server and Lua library run unchanged | The functions that are still missing (`src/agentapi/absent.blood`, `front_plain.blood`) |
| 4 | Done. A session's area and roof come from a small extract of the maps. At 94% of 16,073 places round eleven towns it names the same area as the whole land does | Nearly all others are in the quarters of Dalaran |
| 5 | Done | |
| 6 | New characters play by themselves up to level 3 and back from the dead (`tools/play-realm`), also five at once and two in a group | Higher levels, dungeons, battlegrounds |
| 7 | Built: worker processes, a host that starts a crashed or hanging one again, limits against bad servers and bad Lua | **The proof.** A hundred have played for an hour, and 2,000 for a minute ([BENCHMARKS.md](BENCHMARKS.md)) |
| 8 | Done: `wrathblood play`, and `--picture` of `wrathblood watch` | |
| 9 | Works: windows, streams, pipes, recordings, eight views at once | Eight cameras on a full host of playing clients |
| 10 | The game's own interface runs from the login screen on, with sound, addons, macros and key bindings | A person who plays a whole level with it, on a real screen and with real speakers |

Next comes step 7: many characters for hours on a realm that can bear them, with memory and processor time beside WrathPlus's.
