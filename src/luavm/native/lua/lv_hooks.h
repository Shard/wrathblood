/* What the patched Lua sources ask of the host (see ../PATCHES.md). */
#ifndef lv_hooks_h
#define lv_hooks_h

#include <stdint.h>

#include "lua.h"
#include "lobject.h"

struct lv_image;

/* The frozen block of the state whose allocator data is `ud', or NULL. */
const struct lv_image *lv_frozen (void *ud);

/* The frozen string with this text and hash, or NULL. */
TString *lv_frozen_string (const struct lv_image *g, const char *str, size_t l, unsigned int h);

/* Fields that tables share (rows.c). A row has the values of some columns, a bit for each in `has' and
   `flags', and what lies `under' it has the others. */
typedef struct lv_row {
  struct lv_row *next, **from;  /* among all rows of its state */
  struct lv_vm *vm;
  struct lv_row *under;
  uint32_t refs;                /* the tables and rows that lean on it, and the host */
  uint32_t has;                 /* the columns with a value in `v', which has no gaps */
  uint32_t texts, tables;       /* those of them that are strings and tables; the others are numbers */
  uint32_t flags, yes;          /* the columns that are booleans, and which of them are true */
  Value v[];
} lv_row;

const TValue *lv_row_get (Table *t, const TString *key);
void lv_row_open (Table *t);
void lv_row_left (lua_State *L, Table *t);
struct lv_row *lv_rows (void *ud);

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
