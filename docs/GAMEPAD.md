# Playing with a gamepad

Plug a pad in, or pair it by Bluetooth, before you start or while you play. It works at once, beside the mouse and the keyboard. With several pads, the one you used last counts.

On Linux SDL 3 knows the pads, and nearly all work. On a Mac macOS has to know the pad. It knows those for PlayStation, Xbox and Switch, and many others. A pad that can pose as several (GameSir, 8BitDo) should pose as one of those: PlayStation, Switch, or Xbox by Bluetooth. In "X-input" mode on a cable macOS usually doesn't see a pad at all. The log says so if one is there that macOS can't make sense of.

## What the buttons do

| Button | Alone | With L2 / LT held | With L1 / LB held |
|---|---|---|---|
| Left stick | run where it points, walk if pushed lightly | | |
| Right stick | turn the camera | | |
| Cross / A | jump | action 1 | action 5 |
| Circle / B | next enemy | action 2 | action 6 |
| Square / X | talk, loot, use or attack what is nearest | action 3 | action 7 |
| Triangle / Y | action 3 | action 4 | action 8 |
| R2 / RT | action 1 | previous enemy | target's target |
| R1 / RB | action 2 | last target | quest log |
| D-pad up | nearest friend | action 9 | zoom in |
| D-pad right | bags | action 10 | next action page |
| D-pad down | yourself | action 11 | zoom out |
| D-pad left | character window | action 12 | previous action page |
| Press left stick | run by yourself | | |
| Press right stick | pointer on or off | | |
| Options / Menu | menu, and back out of anything | | |
| Touchpad / View | map | | |
| Share | screenshot | | |

With the pointer on, the right stick moves it, R2 is the left mouse button and R1 the right one. It comes by itself when a spell waits for you to say where. At the login screens it is always on, and Cross clicks too.

In a fight your character looks where the camera looks and steps aside instead of turning round.

To change a button, open the game's own Key Bindings and press the one you want there. Our two extra commands are at the end of the list, under Gamepad. L2 and L1 count as Shift and Ctrl, so the list shows L2 with Cross as `SHIFT-Cross`. If you bind L2 or L1 itself, a short press of it alone does that.

Once you save your key bindings, the pad's are saved with them and stay as you left them.

## Settings

The game has no window for these. Type `/console GamePadCameraYawSpeed 1.5` in the chat. They are kept like all other settings.

| Setting | At first | |
|---|---|---|
| `GamePadEnable` | 1 | 0 switches pads off |
| `GamePadCameraYawSpeed`, `GamePadCameraPitchSpeed` | 1 | how fast the camera turns |
| `GamePadCameraCurve` | 1.5 | 1 is even; more makes small moves finer |
| `GamePadCameraInvertPitch`, `GamePadCameraInvertYaw` | as the mouse, 0 | 1 turns the camera the other way |
| `GamePadDeadZoneLeft`, `GamePadDeadZoneRight` | 0.2, 0.15 | more if the camera or you move by yourselves |
| `GamePadRunThreshold` | 0.5 | how far to push before you run |
| `GamePadTriggerThreshold` | 0.35 | how far to press a trigger |
| `GamePadFaceMovementMaxAngle` | 0 | 0 turns you to where you go, 180 never does, and between them only from that angle on |
| `GamePadFaceMovementMaxAngleCombat` | 180 | the same for fights |
| `GamePadTurnWithCamera` | 1 | you turn with the camera: 0 never, 1 in fights, 2 always |
| `GamePadAnalogMovement` | 1 | 0 makes the left stick eight keys |
| `GamePadEmulateShift`, `GamePadEmulateCtrl`, `GamePadEmulateAlt`, `GamePadEmulateEsc` | `PADLTRIGGER`, `PADLSHOULDER`, none, none | which button is that key |
| `GamePadEmulateTapWindowMs` | 350 | how short a short press is |
| `GamePadCursorLeftClick`, `GamePadCursorRightClick` | `PADRTRIGGER`, `PADRSHOULDER` | the mouse buttons of the pointer |
| `GamePadCursorSpeedStart`, `GamePadCursorSpeedAccel`, `GamePadCursorSpeedMax` | 0.1, 2, 1 | the pointer's speed, in heights of the window a second |
| `GamePadStickAxisButtons` | 0 | 1 makes the ways of the sticks keys too, such as `PADRSTICKUP` |
| `GamePadVibrationStrength` | 1 | 0 to 1, when an addon shakes the pad |

The names are those of today's World of Warcraft where it has them. `GamePadCameraCurve`, the two `GamePadCameraInvert…`, the two `GamePadDeadZone…` and `GamePadTriggerThreshold` are ours.

## For addons

Key names, `C_GamePad`, the `GAME_PAD_…` events, `OnGamePadButtonDown`, `OnGamePadButtonUp`, `OnGamePadStick`, `EnableGamePadButton` and `EnableGamePadStick` are as in today's game. They appear with the first pad. Until then there is no `C_GamePad`, so an old addon finds the game it was written for. A pad that is there at the login is known before any addon loads; for one that comes later, listen to `GAME_PAD_CONNECTED`, which you may register at any time. `C_GamePad` is there when it comes.

`C_GamePad.GetConfig` and its like have nothing to say: the system (on Linux SDL) knows the pads, so there are no configurations. Indexes of buttons begin at 0.
