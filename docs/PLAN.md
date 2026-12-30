# Plan

What gets built, in what order, and how each step is proven. Facts and measurements are in [DESIGN.md](DESIGN.md) and the README.

| | Step | Proven by |
|---|---|---|
| 1 | Many clients in one process log in and stand in the world | Thousands of sessions on the fake realm, then a login on a real one |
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
