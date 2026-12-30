/* What the patched Lua sources ask of the host (see ../PATCHES.md). */
#ifndef lv_hooks_h
#define lv_hooks_h

#include "lua.h"
#include "lobject.h"

struct lv_image;

/* The frozen block of the state whose allocator data is `ud', or NULL. */
const struct lv_image *lv_frozen (void *ud);

/* The frozen string with this text and hash, or NULL. */
TString *lv_frozen_string (const struct lv_image *g, const char *str, size_t l, unsigned int h);

/* The work counter of this state. */
unsigned long long *lv_spent (lua_State *L);

/* Count `units' of work, about one VM instruction each, and raise when the budget is gone. */
void lv_charge (lua_State *L, unsigned long units);

/* The same where nothing may be raised: the run ends at its next instruction. */
void lv_add (lua_State *L, unsigned long units);

/* While on, memory is never refused. Only for the collector's own use: nothing here keeps it from
   starting. Returns what it was. */
int lv_quiet (lua_State *L, int on);

#endif
