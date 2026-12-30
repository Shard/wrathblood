# Cameras

`wrathblood-cameras` draws what clients see while somebody watches: a client from behind or through its eyes, a place near one, many in one picture, or a recording. It gives pictures, live streams and plain frames, and leaves the rest to the program that uses them. It is a program of its own, so programs that play characters need no graphics card.

**Not joined yet:** `wrathblood play` and `wrathblood host` don't open the socket that cameras connect to. Until they use `record.Taped` and `record.Doorway`, only recordings and the empty land can be seen. Everything below was tried with a small stand-in host on a real server.

## Start it

```sh
blood build cameras.main -o out/wrathblood-cameras
export WOW_DATA=~/wow/Data                                            # the Data folder of a 3.3.5a client

out/wrathblood-cameras --look alice --window                          # drag to turn, wheel for distance
out/wrathblood-cameras --look alice --picture alice.png               # one picture, and done
out/wrathblood-cameras --recording hunt.azbwrpk --at 60 --window
out/wrathblood-cameras --look alice --pipe - --bare \
    | ffmpeg -f rawvideo -pix_fmt bgra -s 1280x720 -r 30 -i - alice.mp4
```

It finds the clients by itself, and a host may come and go. `--views` names another folder for their sockets, and `--help` lists the rest.

## Add cameras while it runs

Its first line of output is `{"port":17990,"streams":17991,"token":".."}`. Set `WRATHBLOOD_CAMERAS_TOKEN` to choose the token, and it isn't printed. Both ports are on 127.0.0.1 only.

```sh
export WRATHBLOOD_CAMERAS_TOKEN=$(openssl rand -hex 24)
out/wrathblood-cameras --port 17990 --stream-port 17991 &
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
- **Two hosts may each have an `alice`.** The second is called `alice.2` here. `/sessions` has its own name in `called` and its host in `host`.

## What comes out

| Where | What |
|---|---|
| `/cameras/NAME/picture` | One PNG, or a JPEG with `?format=jpg&quality=80&scale=0.5` |
| `:STREAMS/s/NAME/stream?fps=10` | MJPEG with 1 to 60 pictures a second, as WrathPlus streams it. At most 4 watchers for each camera |
| `"pipe":"/path"` | Plain BGRA frames into a pipe made with `mkfifo`, 0.1 to 240 a second. It begins when somebody reads, and again for the next reader. With `"bare":true` there are only pixels, at a steady rate. Without it each frame has a header of 32 bytes: see `Plain` in [feed.blood](../src/feed/feed.blood) |
| `"window":true` | A window |

The streams take the token of the cameras. A client's own token opens the stream under its name, and only while that camera shows this client.

## Good to know

- A client that nobody watches costs nothing, and a camera that nobody watches draws nothing. After 4 seconds it lets go of its client.
- Cameras share the land. Eight views of one recording took 770 MB, one took 707 MB.
- A camera sees what the server sends to our characters. Far from all of them the land is empty.
- **Recordings are private.** They hold all chat, whispers included. Lines that begin with `.` or `!` are left out, since they may be commands with a password.
