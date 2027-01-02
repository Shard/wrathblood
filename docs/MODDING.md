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
      blood/spin.blood                          code inside the client: see below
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

`world.play` has the game's own animations too, and can lean a body or turn it over, for creatures as well as players:

```lua
world.play(boss, "Attack2H", { through = true, speed = 1.5 })
world.play(player, "Jump", { through = true, seconds = 0.6, spin = { 10.5 } })  -- a somersault
```

On other servers, make an emote of it in `tables.json`, `"600": { "like": 10, "animation": "spin/dance" }`, and let the server play that. Whoever doesn't have the mod sees no animation then.

## Moving, carrying and steering

A server's mod can walk somebody somewhere, have one carry another, or let a player steer someone else. wrathblood needs nothing for that: it all comes in the game's own messages, also from servers other than Leyline. On Leyline they are `world.move`, `world.carry` and `world.control`.

- While the server walks you, and while somebody else steers you, your keys do nothing. Your window shows you where you are all the same.
- A rider is exactly where the server says, counted from the carrier's feet, and your own camera turns with you. So somebody who lies across another's arms looks sideways.
- The jump key lets you off whoever carries you, if the server allows it. In a real vehicle it still doesn't. Addons see a rider as one in a vehicle: `UnitInVehicle("player")`, `CanExitVehicle()` and `VehicleExit()` work.

## Code of its own

Lua can't make a character roll, run up a wall or hang in the air, since none of that is in the game. For this a mod can bring code in [Blood](https://blood-lang.org), the language that wrathblood is written in. It runs 60 times a second inside your character's movement, and says where you go and what your body does.

Such code is built into wrathblood, so you need the source and a build of your own:

```sh
tools/build --mods examples/mods
out/wrathblood setup --mods examples/mods
out/wrathblood play
```

With `--to DIR` the programs go there instead of into `out/`, so the plain wrathblood stays beside it.

No file of wrathblood changes for it. Without mods nothing of this is in the program, and it plays like the stock client.

[`examples/mods/dash`](../examples/mods/dash) is a small one: a key that shoots you eight yards ahead in a somersault. The key is under Key Bindings once the mod is on. This is most of it:

```blood
namespace dash

pub struct Mod {
    left: u64 = 0,
    way: f32 = 0.0,
}

pub fn Mod.step(mut m: Mod, s: modkit.Sees, mut d: modkit.Does, _feel: |[f32; 3], [f32; 3]| -> Option<modkit.Touch>) {
    if s.pressed & 1 != 0 && m.left == 0 && s.me.may_go && !s.me.falls {
        m.left = 15
        m.way = s.way ?? s.look
        d.tells.push("dash")
    }
    if m.left == 0 { return }
    m.left -= 1
    d.go = .Slide { v: modkit.toward(m.way, 32.0) }
    d.face = .Some(m.way)
}
```

- **The package has the name of the mod's folder,** with "_" for "-", and a `Mod` with a default for every field. What it remembers from step to step is in there. Each character has one of its own.
- **`Sees` is what you get:** where you are, your buttons, which way the keys or a gamepad's stick point and the camera looks, and the enemies within 30 yards. `feel(feet, by)` says what stops you on a way, such as a wall, and how it stands.
- **`Does` is what you want:** to go by the keys as always, to stand, `Slide` along the ground, `Leap`, or `Fly` at any speed. wrathblood does the walls, steps, slopes and edges, and tells the server where you are as it does for a run.
- **`plays` is a pose:** an animation of a mod's or of the game's own, such as `Attack1H`, at any moment of it. `.Blow` counts from its start to where the blow falls and on to its end, so a swing lands when you want it to. `lean` turns the whole body over, for flips and spins.
- **Everything else is Lua's.** `ModButton(mod, n, down)` presses your buttons, `ModSend(mod, text)` sends the code a word, and what it puts into `tells` comes out as the event `MOD_CODE` with the mod's name and the text. `GetModCode(i)` names the mods that are built in. They are only there if any is.

It's all in [`src/modkit/modkit.blood`](../src/modkit/modkit.blood), which is short. Tests go beside the code, in files that end with `_tests.blood`.

**The code can't touch your files, the network or the clock:** the compiler refuses it. Other than that it has your character, so read what you build.

Whoever is rooted, stunned, dead, swimming, or led by the server goes by the game's rules, whatever a mod says. The server has the last word on where you are. Leyline takes what it's sent, as long as it makes sense; other servers may throw out somebody who moves faster than they should.

**Others see your poses only if the server lets them.** On Leyline a mod there says so with `world.rule(player, "own_moves", true)`, and [the realm's owner must allow mods that trust players' games](https://github.com/Shard/leyline/blob/master/docs/MODDING.md#whom-the-server-believes). You needn't do anything in your code: wrathblood says when a pose begins, and again when it goes on otherwise than it began. On other servers people see where you go, but not your poses.

## Mods from the server

A server's mods can run Lua in your interface and send you files, if you allow it:

```sh
wrathblood setup --server-mods on
```

**It runs like any addon of yours, so only allow it for servers you trust.** It's off unless you turn it on, and `WOW_SERVER_MODS=on` or `off` does so for one start. It works with `--mods` or without it.

On [Leyline](https://github.com/Shard/leyline) that is the `client.lua` in a mod's folder: [its guide](https://github.com/Shard/leyline/blob/master/docs/MODDING.md#client-code) shows how it talks with the server's half. You don't need Leyline's addon for it. If you have it in `~/.wrathblood/AddOns`, it does the work instead.

### Files from the server

A Leyline sends what is in its mods' `client` folders to everybody who plays with `wrathblood play` and has allowed its mods. Nobody has to copy a folder by hand.

1. You come into the world, and wrathblood compares the server's files with yours. If some are missing or older, it asks you once: which mods, how many files and how large. Nothing is fetched before you press Yes.
2. **Yes** fetches only what you don't have, with a small bar at the top of the screen. **No** leaves everything as it is until the server has something newer again.
3. Models, textures and animations count at once. Tables, sounds, addons, pictures of the interface, land and buildings count when you log in again: the window then closes and opens once more by itself. The chat says which it is.

Files that the server takes away go here too, without a question.

- **They count only on that server.** Each server has a folder of its own, `~/.wrathblood/ServerMods/ADDRESS-PORT`. With another server, or with `--server-mods off`, nothing of it is loaded. To get rid of it, delete the folder.
- **If you have the same mod yourself,** the server's state of it counts on that server and yours everywhere else, since both halves of a mod have to fit. If yours is the same to the last byte, nothing is fetched and yours counts. All of the server's files go before yours.
- **Your own folder of mods is never touched,** and you don't need to have one.
- **Lua in them runs like an addon.** It only counts as part of an addon, `Interface/AddOns/Name/`. A server can't replace the game's own windows, such as the login screen.
- **Blood code is only stored.** wrathblood never builds or runs it by itself. It tells you that the mod has code and which folder to build from: `tools/build --mods ~/.wrathblood/ServerMods/ADDRESS-PORT/mods`. Read it first.
- If the line breaks, everything stays as it was, and what has come already isn't fetched again.
- If a server's files keep the game from starting, `WOW_SERVER_MODS=off wrathblood play` goes without them.

Agents and hosts fetch nothing, and a window with Leyline's own addon doesn't either. `wrathblood watch` shows your own mods only.

The files come from the server whose address you typed, over its login port. Every name, size and SHA-256 is checked here again, and there can be 4,096 files, 64 MB each and 512 MB in all. [Leyline's guide](https://github.com/Shard/leyline/blob/master/docs/MODDING.md#how-they-are-sent) has the messages, and so does [`src/wire/parcels.blood`](../src/wire/parcels.blood).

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
- `tools/build --mods` takes one folder. Who wants the code of his own mods and of a server's in one build has to put them together.
- A model in a window has no fog.
- A mod's own code isn't loaded while you play. You build it in, and wrathblood tells you at the start when it isn't there or has changed.

## How it works

The first time, wrathblood packs all of the mods into one archive in `~/.wrathblood/Cache`, and makes it anew only when something has changed. All clients on the machine share it like the game's own archives, so mods cost no extra memory per client.
