# Mods

wrathblood is a stock 3.3.5a client until you turn mods on:

```sh
wrathblood setup --mods ~/leyline/mods.d
```

From then on every command uses them, `play`, `watch`, `agent` and `host` alike. `--mods off` turns them off again, and `WOW_MODS=off` does so for one start.

With mods on, wrathblood also loads the patches that a stock client of build 12340 leaves out: `patch-4.MPQ` and higher, and lettered ones such as `patch-A.MPQ`.

Addons need none of this. They go into `~/.wrathblood/AddOns`.

## A mod's folder

A mod is a folder, and the same one works for [Leyline](https://github.com/Shard/leyline) and for wrathblood. What is in its `client` folder is for the client:

```
mods.d/
  spin/
    main.lua, client.lua                        for Leyline: see below
    client/
      tables.json                               new and changed rows of the game's tables
      Creature/Wolf/WolfSkinDiseased.blp        any file, under the name the game has for it
      Interface/AddOns/Spin/Spin.toc            an addon that comes with the mod
```

A file there takes the place of the game's own, or adds a new one: models, textures, sounds, maps, whole `.dbc` files, the interface's Lua and XML. Letter case doesn't matter.

If two mods have the same file, the one whose folder comes later in the alphabet wins. Start wrathblood again to see a change.

## tables.json

Most mods only need a few rows of a table, so you write just those:

```json
{
  "Emotes": {
    // A new emote that begins as number 10, dancing.
    "600": { "like": 10, "animation": 507 },
  },
  "CreatureDisplayInfo": {
    // One of the game's own, three times as large.
    "31049": { "size": 3 },
  },
}
```

- A row goes by its number. If the game has it, only what you write changes. If not, it's new, and everything else is as in the row it is `like`, or 0.
- Rows of several mods end up in the same table, so mods don't get in each other's way.
- A column goes by its number, counted from 0, or by a name from the list below. By number, write a fraction with a point: `1.0`, not `1`.
- Comments and a comma after the last entry are fine.
- If something is wrong, wrathblood starts without those rows, and says which file and line it was and why.

| Table | Names |
|---|---|
| `Spell` | `name`, `rank`, `text`, `aura_text`, `icon`, `visual` |
| `SpellIcon`, `GameObjectDisplayInfo` | `file` |
| `CreatureDisplayInfo` | `model`, `size`, `skin_1` to `skin_3`, `sound` |
| `CreatureModelData` | `file`, `size` |
| `ItemDisplayInfo` | `model_1`, `model_2`, `skin_1`, `skin_2`, `icon`, `visual` |
| `Emotes` | `animation`, `flags`, `sound` |
| `AnimationData` | `name`, `weapons`, `instead` |
| `SoundEntries` | `type`, `name`, `file_1` to `file_4`, `folder`, `volume`, `near`, `far` |

[wowdev.wiki](https://wowdev.wiki/Category:DBC) describes the columns of all tables. Look for version 3.3.5.12340.

An animation can have any number up to 65535, as long as the model has it.

## Mods from the server

A server's mods can run Lua in your interface, if you allow it:

```sh
wrathblood setup --server-mods on
```

**It runs like any addon of yours, so only allow it for servers you trust.** It's off unless you turn it on, and `WOW_SERVER_MODS=on` or `off` does so for one start. It works with `--mods` or without it.

On [Leyline](https://github.com/Shard/leyline) that is the `client.lua` in a mod's folder: [its guide](https://github.com/Shard/leyline/blob/master/docs/MODDING.md#client-code) shows how it talks with the server's half. You don't need Leyline's addon for it. If you have it in `~/.wrathblood/AddOns`, it does the work instead.

Models, textures and tables don't come from the server. Players need the mod's folder for those.

## What an addon can do

Addons get the same Lua as in the game. wrathblood runs the game's own interface files, so what they need is mostly there. The gaps are listed under [What's missing](../README.md#whats-missing).

### Models in windows

`SetModel` shows any model by its file, one from a mod too, as in the original client:

- `PlayerModel` and `DressUpModel` show the whole figure from the front, with light.
- `Model` looks through one of the file's own cameras: 0 is the portrait and 1 the whole figure. A file without cameras is seen flat, with its middle in the lower left corner of the frame, and `SetModelScale` and `SetPosition` count.
- A `Model` has no light until you call `SetLight`, so most things in it are black.
- Most creatures get their skin from a table and are white when loaded by file. `SetCreature` on a `PlayerModel` shows them with it.

## Not there yet

- A file that lies in your client's folder as it is, outside of a mod, isn't loaded. Put it into a mod.
- The list of addons before you enter the world doesn't show those that come with a mod.
- A model in a window always plays a sequence from its beginning, whatever `SetSequenceTime` says, and has no fog.

## How it works

The first time, wrathblood packs all of the mods into one archive in `~/.wrathblood/Cache`, and makes it anew only when something has changed. All clients on the machine share it like the game's own archives, so mods cost no extra memory per client.
