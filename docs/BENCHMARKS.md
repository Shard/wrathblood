# Benchmarks

Measured on 31 December 2026 on a Mac Studio with an M5 Ultra (36 cores, 256 GB), macOS 27.2. 100% is one full CPU core. Memory is the sum over all of a client's processes.

## How it was done

- `tools/fleet` starts a fresh Leyline, makes new characters of every race, and lets them play with WrathPlus's Lua library: quest, fight, loot, die and come back. Both clients get the same script over the same control port, and are asked for each character's state once a second.
- Every number is one minute of play, after a warm-up. Where two rounds were run, both are given.

## Drawing the same

Ten characters, one process for each, in both clients. Both draw whole pictures, the world and the game's interface, where nobody sees them. The view distance is 777 yards and nothing is smoothed.

| | WrathPlus | wrathblood |
|---|---:|---:|
| CPU, 1280x720 at 30 fps | 872% and 872% | 133% and 151% |
| CPU, 640x360 at 5 fps | 170% and 184% | 36% and 32% |
| Memory, 1280x720 | 32.2 and 31.9 GB | 12.8 GB, both |
| Memory, 640x360 | 31.1 and 30.9 GB | 12.5 GB, both |
| Pictures really made at 30 fps | 24 to 26 | 30 |

- **The graphics card's own work isn't measured,** only what the programs take of the processor and of memory.
- **WrathPlus sees 350 yards by default.** Then it took 832% and 830% at 1280x720 and 30 fps, 195% and 180% at 640x360 and 5 fps, and 25 GB.

## Without pictures

An agent that plays by text needs none. wrathblood then runs many characters in one process, without the interface. WrathPlus has nothing like it: it always draws, at least 64x64 once a second, and always loads the interface. Ten of its clients took 62% and 61% that way, and 24.5 and 24.7 GB. Ten of wrathblood's took 2.0% and 2.1%, and 0.17 and 0.16 GB. That compares what each can do at the least, and not the same work.

## Watching with cameras

`wrathblood watch` can draw characters that run without pictures. It draws only the world, not the interface. Ten characters in one process with a camera each took 26% and 24% of a core at 640x360 and 5 fps, and 132% and 133% at 1280x720, where it got to 25 to 28 fps instead of 30. Memory was 2.5 to 2.9 GB for all together.

## Many characters

Without pictures. Leyline ran on the same machine and isn't in the numbers.

| Characters | CPU | Memory | Gained experience in that minute |
|---:|---:|---:|---:|
| 1 | 0.5% | 0.12 GB | 1 |
| 10 | 2% | 0.16 GB | 9 |
| 100 | 21% | 0.22 GB | 72 |
| 250 | 40% | 0.33 GB | 104 |
| 500 | 68% | 0.72 GB | 117 |
| 1,000 | 193% | 1.7 GB | 170 |
| 2,000 | 517% | 4.1 GB | 259 |

These are the averages of two rounds, which differed by less than 10%.

- **Big crowds run out of things to kill.** All of them start in the same few places, so most of the 1,000 were waiting or searching. Spread out and all fighting, they would take more.
- **What a character costs depends mostly on how many others it sees.** With 2,000 that was around 200.
- **At 2,000 Leyline is the limit.** It uses a whole core and takes 60 to 80 ms to answer. Up to 1,000 it takes less than 5 ms.

## Over an hour

100 characters played for 70 minutes. Nobody was lost and Lua raised no error. They took 16% to 20% of a core all the time, killed about 7,000 creatures, handed in 655 quests and reached level 4 on average.

Memory grew from 0.23 GB after ten minutes to 0.33 GB. Most of that is the cache of maps that routes are found on, which fills as characters spread out, up to 256 MB in each process. With `--nav-mb 24` the same 100 characters stayed between 0.17 and 0.19 GB for ten minutes.

## Do it yourself

`tools/fleet --help` says what it needs. For the first table:

```sh
FLEET_DRAW=1280x720@30 tools/fleet ours 10 60
FLEET_DRAW=1280x720@30 FLEET_WRATHPLUS=/path/to/wrathplus tools/fleet theirs 10 60
```
