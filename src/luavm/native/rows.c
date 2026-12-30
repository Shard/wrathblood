/* Tables whose fields are written down once and shared: what `AgentNearby' tells of everybody in view.

   Its list has a hundred tables of twenty fields, a library asks for it ten times a second, and most of
   them are read in two or three fields and dropped. So the fields stand in a row outside of the table,
   and any number of tables may lean on one row. Such a table answers a read from its row. Whatever else
   is done to it, a write, a walk with `next' or a look at a field that is a table itself, gives it fields
   of its own first, set in the order of the columns, so that no code can tell it from one that was
   filled when it was made: also `pairs' goes through it in the same order.

   A second, short row may lie over the first and hides some of its columns: where somebody is changes
   far more often than who he is.

   The host holds rows by their address and counts as one of those who lean on them. The collector marks
   what every row of the state holds, so nothing in a row needs a write barrier. A field that is a table
   is only a pattern, which is never given away: each table over the row gets its own copy. */
#include <stdlib.h>
#include <string.h>

#include "luavm.h"
#include "ldo.h"
#include "lgc.h"
#include "lstring.h"
#include "ltable.h"

#define VM(h) ((lv_vm *)(uintptr_t)(h))
#define ROW(h) ((lv_row *)(uintptr_t)(h))

/* `luavm.Column' has the same names in the same order. */
static const char *const COLUMNS[LV_COLUMNS + 1] = {
  "guid", "kind", "name", "title", "creature_type", "entry", "x", "y", "z", "distance", "level", "health",
  "health_max", "dead", "reaction", "in_combat", "lootable", "tapped", "tapped_by_me", "target", "npc",
  "quest", "classification", "critter", "go_type", "lock", "taxi", "quests", NULL
};

const char *lv_column_name (int i) { return COLUMNS[i]; }

/* A place for each column by the hash of its name, no two at the same one. False if there is no such way. */
int lv_find_columns (lv_image *g) {
  uint32_t by;
  for (by = 0x9e3779b1u; by != 1; by += 2) {
    int i;
    memset(g->column_at, 0xff, sizeof g->column_at);
    for (i = 0; i < LV_COLUMNS; i++) {
      uint8_t *at = &g->column_at[(uint32_t)(g->columns[i]->tsv.hash * by) >> 24];
      if (*at != 0xff) break;
      *at = (uint8_t)i;
    }
    if (i == LV_COLUMNS) { g->column_by = by; return 1; }
  }
  return 0;
}

/* Puts what a row has in a column into `o', or nil. */
static void in_row (const lv_row *r, uint32_t c, TValue *o) {
  uint32_t bit = 1u << c;
  while (r && !((r->has | r->flags) & bit)) r = r->under;
  if (r == NULL) { setnilvalue(o); return; }
  if (r->flags & bit) { setbvalue(o, (r->yes & bit) != 0); return; }
  o->value = r->v[__builtin_popcount(r->has & (bit - 1))];
  o->tt = r->texts & bit ? LUA_TSTRING : r->tables & bit ? LUA_TTABLE : LUA_TNUMBER;
}

static size_t size_of_row (const lv_row *r) { return sizeof(lv_row) + (size_t)__builtin_popcount(r->has) * sizeof(Value); }

/* ---- the tables ---- */

static void let_go (lv_row *r, lua_State *L) {
  while (r && --r->refs == 0) {
    lv_row *under = r->under;
    *r->from = r->next;
    if (r->next) r->next->from = r->from;
    luaM_freemem(L, r, size_of_row(r));
    r = under;
  }
}

/* The table is gone. */
void lv_row_left (lua_State *L, Table *t) {
  lv_row *r = (lv_row *)t->array;
  t->array = NULL; t->leans = 0;
  let_go(r, L);
}

/* Gives a table fields of its own. It may be anywhere in a run, also between two steps of the collector,
   and nothing here lets that take one. */
void lv_row_open (Table *t) {
  lv_row *r = (lv_row *)t->array;
  lv_vm *v = r->vm;
  lua_State *L = v->L;
  int quiet = lv_quiet(L, 1);
  uint32_t c;
  t->array = NULL; t->leans = 0;
  luaH_room(L, t, LV_ROW_FIELDS);
  for (c = 0; c < LV_COLUMNS; c++) {
    TValue o;
    in_row(r, c, &o);
    if (ttisnil(&o)) continue;
    if (ttistable(&o)) sethvalue(L, luaH_setstr(L, t, v->image->columns[c]), luaH_copy(L, hvalue(&o)))
    else setobj2t(L, luaH_setstr(L, t, v->image->columns[c]), &o);
  }
  if (isblack(obj2gco(t))) luaC_barrierback(L, t);
  let_go(r, L);
  lv_quiet(L, quiet);
  lv_add(v->cur, 100);
  /* The cap holds for these fields too, but whoever looks into a table can't be told here. */
  if (!quiet && v->used > v->max) { v->swollen = 1; v->cur->hookcount = 1; }
}

/* t[key] of a table over a row. The answer stands in a place of the state's own until the next one: whoever
   reads a field copies it at once. */
const TValue *lv_row_get (Table *t, const TString *key) {
  const lv_row *r = (const lv_row *)t->array;
  const lv_image *g = r->vm->image;
  uint8_t c = g->column_at[(uint32_t)(key->tsv.hash * g->column_by) >> 24];
  TValue *o = &r->vm->told;
  if (c == 0xff || g->columns[c] != key) return luaO_nilobject;
  in_row(r, c, o);
  if (!ttistable(o)) return o;
  lv_row_open(t);
  return luaH_getstr(t, (TString *)key);
}

struct lv_row *lv_rows (void *ud) { return ((lv_vm *)ud)->rows; }

/* The state is gone, and what the host still held goes too. */
void lv_rows_close (lv_vm *v) {
  while (v->rows) { lv_row *next = v->rows->next; free(v->rows); v->rows = next; }
}

/* ---- what Blood calls ---- */

static lv_row *new_row (lv_vm *v, uint32_t has) {
  lv_row *r = luaM_malloc(v->L, sizeof(lv_row) + (size_t)__builtin_popcount(has) * sizeof(Value));
  r->vm = v; r->under = NULL; r->refs = 1; r->has = has; r->texts = r->tables = r->flags = r->yes = 0;
  r->next = v->rows; r->from = &v->rows;
  if (r->next) r->next->from = &r->next;
  v->rows = r;
  return r;
}

/* A new row is written into the state's draft: only natives do that, and while they run nothing collects. */
void lv_row_begin (uint64_t h) {
  uint32_t i;
  for (i = 0; i < LV_COLUMNS; i++) setnilvalue(&VM(h)->draft[i]);
}

void lv_row_num (uint64_t h, uint32_t c, double n) { if (c < LV_COLUMNS) setnvalue(&VM(h)->draft[c], n); }
void lv_row_bool (uint64_t h, uint32_t c, uint32_t b) { if (c < LV_COLUMNS) setbvalue(&VM(h)->draft[c], b != 0); }

void lv_row_text (uint64_t h, uint32_t c, const uint8_t *s, size_t n) {
  lua_State *L = VM(h)->cur;
  if (c < LV_COLUMNS) setsvalue(L, &VM(h)->draft[c], luaS_newlstr(L, n ? (const char *)s : "", n));
}

/* The value on top, which goes. */
void lv_row_put (uint64_t h, uint32_t c) {
  lua_State *L = VM(h)->cur;
  if (lua_gettop(L) == 0) return;
  if (c < LV_COLUMNS) setobj(L, &VM(h)->draft[c], L->top - 1);
  L->top--;
}

/* The draft as a row that the caller holds. */
uint64_t lv_row_end (uint64_t h) {
  lv_vm *v = VM(h);
  uint32_t i, n = 0, has = 0, flags = 0;
  lv_row *r;
  for (i = 0; i < LV_COLUMNS; i++) {
    const TValue *o = &v->draft[i];
    if (ttisboolean(o)) flags |= 1u << i;
    else if (ttisnumber(o) || ttisstring(o) || ttistable(o)) has |= 1u << i;
  }
  r = new_row(v, has);
  r->flags = flags;
  for (i = 0; i < LV_COLUMNS; i++) {
    const TValue *o = &v->draft[i];
    if (flags & 1u << i) { if (bvalue(o)) r->yes |= 1u << i; }
    else if (has & 1u << i) {
      r->v[n++] = o->value;
      if (ttisstring(o)) r->texts |= 1u << i;
      else if (ttistable(o)) r->tables |= 1u << i;
    }
  }
  return (uint64_t)(uintptr_t)r;
}

/* A row of numbers that hides the columns from `first' on of `under', a row without another under it. `old' is
   the one it replaces, or 0: it goes, or is written anew when nobody else leans on it. */
uint64_t lv_row_over (uint64_t h, uint64_t old, uint64_t under, uint32_t first, const double *x, size_t n) {
  lv_vm *v = VM(h);
  lv_row *r = ROW(old);
  uint32_t has;
  size_t i;
  if (first >= LV_COLUMNS) n = first = 0;
  if (n > LV_COLUMNS - first) n = LV_COLUMNS - first;
  has = ((1u << n) - 1) << first;
  if (r == NULL || r->refs != 1 || r->under != ROW(under) || r->has != has) {
    lv_row *next = new_row(v, has);
    next->under = ROW(under);
    next->under->refs++;
    let_go(r, v->L);
    r = next;
  }
  for (i = 0; i < n; i++) r->v[i].n = x[i];
  return (uint64_t)(uintptr_t)r;
}

void lv_row_drop (uint64_t h, uint64_t r) { let_go(ROW(r), VM(h)->L); }

/* Pushes a list with a new table over each of these rows. */
void lv_push_rows (uint64_t h, const uint64_t *rows, size_t n) {
  lv_vm *v = VM(h);
  lua_State *L = v->cur;
  Table *list;
  size_t i;
  if (v->overflow || !lua_checkstack(L, 2)) { v->overflow = v->running; return; }
  if (n > 1u << 16) n = 1u << 16;
  lua_createtable(L, (int)n, 0);
  list = hvalue(L->top - 1);
  for (i = 0; i < n; i++) {
    Table *t = luaH_new(L, 0, 0);
    t->array = (TValue *)ROW(rows[i]);
    t->leans = 1;
    ROW(rows[i])->refs++;
    sethvalue(L, &list->array[i], t);
  }
}
