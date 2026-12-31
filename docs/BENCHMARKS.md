# Benchmarks

Measured on 31 December 2026 on a Mac Studio with an M5 Ultra (36 cores, 256 GB), macOS 27.2. 100% is one full CPU core. Memory is the sum over all of a client's processes.

## How it was done

- `tools/fleet` starts a fresh Leyline, makes new characters of every race, and lets them play with WrathPlus's Lua library: quest, fight, loot, die and come back. Both clients get the same script over the same control port, and are asked for each character's state once a second.
- Every number is one minute of play, after a warm-up. Where two rounds were run, both are given.
- WrathPlus runs one process for each character, and always loads the game's interface. wrathblood runs many characters in one process.

## Ten characters

| | WrathPlus | wrathblood |
|---|---:|---:|
| No pictures (WrathPlus: 64x64, once a second) | 62% and 61% | 2.0% and 2.1% |
| 640x360 at 5 fps | 190% and 266% | 26% and 24% |
| 1280x720 at 30 fps | 790%, one round | 132% and 133% |
| Memory, no pictures | 24.5 and 24.7 GB | 0.17 and 0.16 GB |
| Memory, 640x360 | 25.3 GB, both | 2.9 and 2.5 GB |
| Memory, 1280x720 | 25.7 GB | 2.7 and 2.6 GB |

With pictures, wrathblood's numbers are for the characters with the game's interface loaded, plus the program that draws them, with one camera for each character and every picture read by another program.

What to keep in mind:

- **The pictures aren't quite the same.** WrathPlus draws the interface on top of the world, and wrathblood's cameras draw only the world.
- **Not every picture came in time.** At 30 fps wrathblood's cameras made 25 to 28. What WrathPlus made wasn't counted.
- **WrathPlus with one picture a second is slow to react.** It takes a second to answer, so its characters fought less.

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

```sh
tools/fleet --help
```
