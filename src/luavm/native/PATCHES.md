# The Lua in here

`lua/` is Lua 5.1.5 as WrathPlus carries it (`third_party/lua-src`, from `lua-src-rs` 550.0.0), MIT:
see `lua/LICENSE`. Left out are the parts that reach outside of a state: `liolib.c`, `loslib.c`,
`loadlib.c`, `ldblib.c` and `linit.c`.

## From WrathPlus

- `lstrlib.c`: one call of a pattern function ends after 100,000,000 matcher steps or 200 nested ones.
- `lbaselib.c`: `pcall` and `xpcall` reserve the slot of their status before the call.

## Ours

Each place says `wrathblood`. `lua/lv_hooks.h` is what they ask of the shim.

| File | What | Why |
|---|---|---|
| `lstate.h`, `lstate.c` | `global_State` has a pointer to the frozen block, set before the first string | the strings and code all states share |
| `lstring.c` | `luaS_newlstr` looks in the frozen block before it makes a string | equal strings must have one address |
| `lstring.h`, `lgc.c`, `llex.c` | the mark, the fixed bit and the reserved word are only written where they change something | the frozen block is in memory that can't be written |
| `lgc.c` | the hook stays on in a `__gc` function | or it could run for ever |
| `lgc.c` | shrinking the string table and the buffer is never refused memory | at the cap a collection would raise the error it is there to end |
| `lgc.c` | the next cycle waits for at least 8 KB | a state of a few KB would collect all the time |
| `lstrlib.c`, `ltablib.c`, `ltable.c`, `lvm.c`, `lbaselib.c`, `ldebug.c` | loops are charged to the instruction budget: matcher steps, `rep`, `insert`, `remove`, `concat`, `sort`, `maxn`, `next` over cleared slots, comparing long strings, `tonumber` with a base, walking down a deep stack | the count hook doesn't see time spent in C |
| `ldo.c`, `lvm.c`, `lstring.c`, `lobject.c`, `lauxlib.c`, `lapi.c`, `lstrlib.c` | also charged: calls and their arguments, many results or varargs, frames of many registers, texts that exist already, long chains of equal hashes, numbers to text and back, format items, each error thrown | one instruction may move 8,000 values or read a megabyte |
| `lcode.c`, `lparser.c` | also charged: walking a list of jumps, looking up a name | each `break` walks past all before it |
| `lgc.c` | also charged: a unit for 8 bytes marked or swept | `setpause` 0 collects all the time |
| `lbaselib.c` | `unpack` counts its range in 64 bits | the count of an int range may not fit an int, and values were written past the stack |
| `ltable.c` | `#t` of a table made to mislead it stops at any border | it searched all of it from 1 |
| `lvm.c` | text of more than 4,096 bytes is not a number | nobody means one, and reading it takes time by the square |
| `lobject.h`, `ltable.c`, `ltable.h`, `lgc.c` | a table may lean on a row outside of it (`leans`): `luaH_getstr` reads there, and whatever else touches the table gives it fields of its own first; the collector marks what rows hold | hundreds of tables of twenty fields each are made ten times a second and hardly read: see `rows.c` |
| `luaconf.h` | `LUAL_BUFFERSIZE` is 1,024 everywhere | glibc's `BUFSIZ` is 8,192, and 200 nested calls may each have one on the C stack |

The C is built with `-fwrapv`, because Lua looks for overflow after it happened.

To see all of it: `diff -r lua <WrathPlus>/third_party/lua-src/lua-5.1.5`.
