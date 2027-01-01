# Cameras

`wrathblood watch` draws what clients see while somebody watches: a client from behind or through its eyes, a place near one, many in one picture, or a recording. It gives pictures, live streams and plain frames, and leaves the rest to the program that uses them. It is a program of its own, so programs that play characters need no graphics card.

## Start it

```sh
wrathblood watch                                              # everyone in one picture
wrathblood watch alice                                        # drag to turn, wheel for distance
wrathblood watch alice --picture alice.png                    # one picture, and done
wrathblood watch --recording hunt.azbwrpk --at 60 --window
wrathblood watch alice --pipe - --bare \
    | ffmpeg -f rawvideo -pix_fmt bgra -s 1280x720 -r 30 -i - alice.mp4
```

It finds the clients of `wrathblood host`, `wrathblood agent` and `wrathblood play` by itself, and they may come and go. `--help` lists the rest.

- **What a client is called:** in `host` by its name in the roster (`alice`), in `agent` and `play` by its character's name (`Alice`), once that is in a world.
- **Where they meet:** in a folder that only you can open. `--views DIR` names another, for the clients and for the cameras. A client with `--views none` can't be watched.
- **To make a recording:** `wrathblood agent --record hunt.azbwrpk`, or `wrathblood host --record DIR` for a file of each session. It has a client's whole session, and it is complete once the client has ended.

## Add cameras while it runs

Its first line of output is `{"port":17990,"streams":17991,"token":".."}`. Set `WRATHBLOOD_CAMERAS_TOKEN` to choose the token, and it isn't printed. Both ports are on 127.0.0.1 only.

```sh
export WRATHBLOOD_CAMERAS_TOKEN=$(openssl rand -hex 24)
wrathblood watch --port 17990 --stream-port 17991 &
api() { curl -s -H "Authorization: Bearer $WRATHBLOOD_CAMERAS_TOKEN" "$@"; }

api localhost:17990/sessions                                          # who can be watched
api localhost:17990/cameras/alice/picture -o alice.png                # every client has a camera of its name
api localhost:17990/cameras -d '{"name":"gate","place":[-8945,-130,84],"map":0,"distance":25}'
api localhost:17990/cameras -d '{"name":"duo","wall":["alice",{"look":"bob","from":"eyes"}]}'
api -X PATCH localhost:17990/cameras/gate -d '{"look":"alice"}'       # hop to somebody else
api -X DELETE localhost:17990/cameras/gate
```

- **What it looks at** is one of `look` (a client), `place` or `eye` (with `map`), `recording` (with `at` and `speed`) and `wall` (a list, or `"*"` for all). `yaw`, `pitch`, `distance`, `size`, `fps`, `pipe` and `window` say how. All of them are in [spec.blood](../src/cameras/spec.blood), and all requests in [control.blood](../src/cameras/control.blood).
- **An answer also says how the camera is.** `waits` says why there is no picture, or that the client's host stands still. `plays` says where a recording is, and `damaged` that a part of the file is missing.
- **Of a client in no world there is no picture.** Its own port says so at once, and `/cameras/NAME/picture` after 2.5 seconds, since it may be on its way from one map to another.
- **Two hosts may each have an `alice`.** The second is called `alice.2` here. `/sessions` has its own name in `called` and its host in `host`.

## Through a client's own port

While the cameras run, `GET /screenshot` and `GET /stream` on a client's control port work as in WrathPlus, with `format`, `quality`, `scale` and `fps`. So does `take_screenshot` of WrathPlus's MCP server, and the page `/view` shows the picture. Without cameras both answer 501 and say how to start them.

`GET /point?u=320&v=180` says what is at a pixel of the last screenshot, or of an older one with `&frame=N`: its place in the world, or only which way it is when nothing is there. `AgentPoint(u, v)` in Lua has the way only, since it can't wait for the cameras.

```sh
agent() { curl -s -H "Authorization: Bearer $WOW_AGENT_TOKEN" "$@"; }

agent localhost:17980/s/alice/screenshot -o alice.png                 # `host`; with `agent` just /screenshot
agent "localhost:17980/s/alice/stream?fps=30"                         # says where the stream is, with a 307
```

The stream itself is at the cameras' port. It takes the token of the client's own session or that of the cameras. The host's `WOW_AGENT_TOKEN` opens it only if the cameras have the same one: start them with `WRATHBLOOD_CAMERAS_TOKEN=$WOW_AGENT_TOKEN`.

## What comes out

| Where | What |
|---|---|
| `/cameras/NAME/picture` | One PNG, or a JPEG with `?format=jpg&quality=80&scale=0.5` |
| `:STREAMS/s/NAME/stream?fps=10` | MJPEG with 1 to 60 pictures a second, as WrathPlus streams it. At most 4 watchers for each camera |
| `"pipe":"/path"` | Plain BGRA frames into a pipe made with `mkfifo`, 0.1 to 240 a second. It begins when somebody reads, and again for the next reader. With `"bare":true` there are only pixels, at a steady rate. Without it each frame has a header of 32 bytes: see `Plain` in [feed.blood](../src/feed/feed.blood) |
| `"window":true` | A window |

The streams take the token of the cameras. A client's own token opens the stream under its name, and only while that camera shows this client.

## Good to know

- A client that nobody watches costs next to nothing, and a camera that nobody watches draws nothing. After 4 seconds it lets go of its client.
- Cameras share the land. Eight views of one recording took 770 MB, one took 707 MB.
- The cameras may crash, stand still or start again. The clients play on, and a stream ends or waits.
- Hosts and cameras must be built from the same source. The cameras refuse others.
- A camera sees what the server sends to our characters. Far from all of them the land is empty.
- **Recordings are private.** They hold all chat, whispers included. Lines that begin with `.` or `!` are left out, since they may be commands with a password.
