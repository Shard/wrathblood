# Rules for working on wrathblood

A World of Warcraft 3.3.5a (build 12340) client in Blood, ported from [WrathPlus](https://github.com/artivus-labs/wrathplus). It exists to run very many clients on one machine. Read [docs/DESIGN.md](docs/DESIGN.md) first.

- Run `tools/check` before you call something done.
- **Memory and CPU per client come first.** Anything every session pays for needs a reason. Shared data is loaded once and lent to sessions, never copied into them.
- **The core is pure.** `srp`, `wire`, `fields`, `proto`, `world`, `session` and `realm` have `caps: []`: no sockets, clock, files or randomness. Time and random bytes come in as arguments. The same input always gives the same result.
- **Nothing from the network may trap.** A trap ends the whole process and every client in it. Read with `std.bytes.Reader`, never index by a number from the wire, and use `@overflow(wrap)` for clocks and counters. Every decoder has a test that cuts its input at each length and one that feeds it junk.
- **A bad packet is counted and skipped.** Only broken framing, a stale movement counter or Warden ends a session. One session's trouble never ends its shard.
- **Port behaviour, not structure.** At the top of a ported file, name the WrathPlus files it comes from and what was left out. Bring their expected values along as tests, and break the port on purpose once to see the test fail.
- **Trust WrathPlus first.** It has had a lot of testing and fixing, its Lua and addon support most of all, so follow those closely. Leyline is younger: when the two disagree, suspect leyline first. Where WrathPlus is clearly wrong, do what is right, say so at the top of the file, and add a line to [docs/WRATHPLUS-ISSUES.md](docs/WRATHPLUS-ISSUES.md). Don't stop to investigate what doesn't block you.
- **Use 3.3.5a flag bits everywhere.** WrathPlus still uses 1.12 bits in places.
- **Never commit game files,** or anything made from them. Tests that need them are skipped, and say so, when `WOW_DATA` isn't set.
- **Git is local, and the lead commits.** Agents may read it (`git log`, `git diff`, `git show`), and change nothing: no add, commit, stash, checkout, reset or clean, since others have unfinished work in the same folder. Nothing is pushed until the owner says so.
- **Don't copy code from leyline or AzerothCore.** They are GPL; wrathblood is MIT or Apache-2.0. Running them as separate servers to test against is fine.
- **Never use `pkill`, `killall` or a list from `pgrep` to end programs.** End what you started, by its process ID. On a Mac `pkill -f NAME -n` takes `-n` for a second pattern and ends every program of the owner that has "-n" in its command line: it happened here on 30 December 2026.
- **`bench` only talks to this machine.** It opens thousands of connections, so it refuses any address that isn't loopback.

## Who works where today

Several agents share this folder in the night after 30 December 2026. Until this section is gone, change only the files of your own task. In files that several need (`names`, `events`, `notes*`, `front`, `absent`, `play`, `game`, the `package.blood` files, `desktop/main|sit|round`), add single lines, and merge three ways before you save:

- Sound: `src/sound` (new), and new files `desktop/ears*.blood`
- Screens before the world: new files `agentapi/screens*.blood`, `wrathblood/screens*.blood` and `desktop/screens*.blood`
- Figures on those screens: `src/paint`, and new files `scene/booth*.blood`
- Aiming, talents, barber: new files `agentapi/front_{aim,preview,barber}*.blood`, and what they need in `play` and `src/proto`
- Charters and the group finder: new files `agentapi/front_{charters,finder}*.blood`, and what they need in `play` and `src/proto`
- Everything else is finished. Fix bugs there, nothing else.

A package that doesn't load stops the whole workspace. If someone else's is broken for the moment, test in a copy without it, and don't repair or remove it here.

## Blood 0.0.26

Blood is pre-alpha and its version is pinned in `workspace.blood`.

- `T.f` that takes a `T` first is a method. There are no imports: write `wire.packed(..)`.
- A package that uses a value whose type comes from another package must list that package in `deps`.
- A closure held in a `let` can't capture. A capturing closure goes straight into the call.
- In an `if` or `match` condition, a trailing closure needs call parentheses: `if v.any({ x => ... }) {`.
- `std.bytes.load_u32_le` traps past the end. `std.bytes.Reader` returns `.None`.
- Linear values such as `std.os.Fd` must be consumed on every path, `?` included.
- A test's name shares the package's namespace with its functions.
- Growing one big `Vec` doubles it. For per-session data, use fixed blocks with a free list.
