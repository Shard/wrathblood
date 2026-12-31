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
    main.lua                                    the server's half, for Leyline
    client/
      tables.json                               new and changed rows of the game's tables
      Creature/Wolf/WolfSkinDiseased.blp        any file, under the name the game has for it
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

## What an addon can do

Addons get the same Lua as in the game. wrathblood runs the game's own interface files, so what they need is mostly there. The gaps are listed under [What's missing](../README.md#whats-missing).

With Leyline's addon in `~/.wrathblood/AddOns`, mods can also send Lua from the server: see [its guide](https://github.com/Shard/leyline/blob/master/docs/MODDING.md#client-code).

## Not there yet

- A file that lies in your client's folder as it is, outside of a mod, isn't loaded. Put it into a mod.
- `client` can't hold an addon. It belongs into `~/.wrathblood/AddOns`.
- A model that an addon loads by its file name (`SetModel`) isn't drawn. Those of units are.

## How it works

The first time, wrathblood packs all of the mods into one archive in `~/.wrathblood/Cache`, and makes it anew only when something has changed. All clients on the machine share it like the game's own archives, so mods cost no extra memory per client.
