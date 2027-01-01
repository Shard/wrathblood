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
      animations/dance.json                     a new animation, called spin/dance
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

The `animation` of an emote is a number that the model has, or the name of a mod's animation, such as `"spin/dance"`.

## Animations

A mod can give a model new animations. Nothing of the model is replaced, and one mod can't get in another's way: the file `client/animations/dance.json` of the mod `spin` is the animation `spin/dance`.

```json
{
  "models": ["human_male", "human_female"],
  "duration_ms": 1200,
  "loop": true,
  "tracks": {
    // The right arm goes up, and the hand to and fro.
    "upper_arm_r": { "rotation": [[0, -0.77, 0, 0, 0.64]] },
    "forearm_r": { "rotation": [[0, -0.35, 0, 0, 0.94], [600, 0.2, 0, 0, 0.98], [1200, -0.35, 0, 0, 0.94]] },
  },
}
```

- `models`: players' bodies by their short names, `human_male` to `draenei_female`, or any model by its file, such as `Creature/Wolf/Wolf.m2`.
- `tracks`: for each bone any of `rotation`, `translation` and `scale`. A key is the milliseconds and then x, y, z, and for a rotation also w, as a quaternion. Between two keys it goes evenly.
- x is ahead, y to the left and z up, in yards. Everything counts from how the model stands at rest, against the bone's parent. At rest no bone is turned: all rotations are 0, 0, 0, 1.
- **Bones without a track go on with what the body does,** so this wave also works on somebody who sits. A bone that only one of the models has is left out for the others.
- `blend_ms` is how long it takes to come and to go: 200 unless you say something else.
- It ends when the unit walks, unless you write `"while_moving": true`.

If something is wrong, wrathblood says which file and line it was and why, and starts without that animation.

### Try it out

Type `/reload` in the game after you've changed something. That reads all mods' animations, models and textures anew, new ones too, and the interface with its addons. If something is wrong, the chat says what, and everything stays as it was. Rows in `tables.json`, sounds, icons, buildings and land need a new start.

### Look at the bones

```sh
wrathblood mod bones human_male
wrathblood mod bones human_male --animation EmoteDance --at 0,500,1000
```

The first lists all bones with their names, parents and places at rest, the points where weapons and the like hang, and all animations. The second says where all of that is at these moments: `at` and `rotation` as you'd see it, and `track` as you'd write it in a file. Both are JSON, for programs and agents too. It also works with your own animations: `--animation spin/dance`.

Names are the same for everybody: `root`, `pelvis`, `spine`, `chest`, `neck`, `head`, `jaw`, and with `_l` or `_r` at the end `shoulder`, `upper_arm`, `forearm`, `hand`, `thumb`, `index`, `middle`, `ring`, `pinky`, `thigh`, `shin`, `foot`, `toe`. Not every body has every bone. The women of the humans, for one, have only `thumb` and `ring`, which moves all the other fingers. A bone without a name goes by its number, as in `bone_24`.

### With Blender

```sh
wrathblood mod rig human_male human.glb
wrathblood mod convert human.glb mods.d/spin/client/animations/dance.json --model human_male --loop
```

The first writes the body with its bones. Import it into Blender as glTF, animate it, and export it as glTF Binary (`.glb`). Don't rename the bones. The second makes a mod's animation of that. `--animation EmoteDance` with `rig` puts one of the game's own in, as something to begin with.

Bones that never move are left out, so they go on with what the body does. `--whole` holds them still.

These files have the game's art in them, so keep them to yourself.

### Play it

In Lua, for you alone:

```lua
if PlayModAnimation then
  PlayModAnimation("player", "spin/dance")
end
```

- `PlayModAnimation(unit, name [, ms])`: Begins it, or goes in at `ms`. It gives 1, or nil and why not. Any unit will do that you see and whose model has the animation.
- `StopModAnimation(unit)`: Ends it.
- `GetModAnimation(unit)`: What it plays, by your addon or by the server: the name, how many milliseconds it is in, and how long it is, or nothing.

They're only there with mods on.

For everybody to see it, the server has to play it. On Leyline a mod does that with `world.play`:

```lua
world.play(player, "spin/dance", { emote = 10 })
world.play(friend, "spin/dance", { emote = 10, with = player, ahead = 1.4, turn = math.pi })
```

All see the same moment, also those who come later. The second one is seen in front of the player and turned to them, without going there. That way you can make scenes with two or more. Whoever doesn't have the mod sees the `emote`. Leyline's guide has the rest.

On other servers, make an emote of it in `tables.json`, `"600": { "like": 10, "animation": "spin/dance" }`, and let the server play that. Whoever doesn't have the mod sees no animation then.

## Moving, carrying and steering

A server's mod can walk somebody somewhere, have one carry another, or let a player steer someone else. wrathblood needs nothing for that: it all comes in the game's own messages, also from servers other than Leyline. On Leyline they are `world.move`, `world.carry` and `world.control`.

- While the server walks you, and while somebody else steers you, your keys do nothing. Your window shows you where you are all the same.
- A rider is exactly where the server says, counted from the carrier's feet, and your own camera turns with you. So somebody who lies across another's arms looks sideways.
- The jump key lets you off whoever carries you, if the server allows it. In a real vehicle it still doesn't. Addons see a rider as one in a vehicle: `UnitInVehicle("player")`, `CanExitVehicle()` and `VehicleExit()` work.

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
- A model in a window has no fog.

## How it works

The first time, wrathblood packs all of the mods into one archive in `~/.wrathblood/Cache`, and makes it anew only when something has changed. All clients on the machine share it like the game's own archives, so mods cost no extra memory per client.
