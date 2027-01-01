/* What the interface (the `ui' package) needs of Lua: tables that stand for its widgets, a method
   table for each class, a shelf for values it keeps, names that reach _G when somebody reads them,
   and the loop that calls its handlers. What a widget is, and in which order handlers run, is
   Blood's to say. A state without an interface runs none of this.

   Blood never waits for Lua. A native that wants handlers to run writes down what is to do and
   returns. Then the loop here asks for one step after the other, and calls the function that a step
   puts on the stack. So no session is lent out while Lua runs, and a handler may do anything,
   even to the frames it was called for.

   In a state with an interface four registry slots, which else the light frames of frames.c use,
   hold: LV_FRAMES the tables of the widgets by index, LV_KIND_METAS a metatable for each class,
   LV_PRIVATE the shelf, LV_EVENTS a closure for each native that is a method. */
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>

#include "luavm.h"
#include "ldo.h"
#include "lfunc.h"
#include "lgc.h"
#include "lstring.h"
#include "ltable.h"

#define NARGS 20    /* arg1 .. arg20: the names the image keeps ready */

/* What a step wants done with the function it pushed. */
enum { HOW_EVENT = 1,    /* the event's own arguments follow, and `event' is one of the globals */
       HOW_PLAIN = 2,    /* no widget and no globals: just call it */
       HOW_RESULT = 4,   /* leave its first result for the next step, nil if it failed */
       HOW_MORE = 8 };   /* there is no function yet, but more to do: only see whether there is time */

struct lv_part {
  uint32_t base;         /* the steps above this many are the ones to run */
  uint32_t due;          /* one more than the base of what the last native wants run; 0: nothing */
  uint32_t how;
  uint32_t shelved;      /* the last place of the shelf ever used */
  uint32_t free;         /* the first free place, each of which holds the next */
  uint32_t at, handle;   /* the place and the widget of the function to call next, 0 when it isn't a widget's */
  uint32_t failed;       /* a handler that had a budget of its own ended for want of it, 1, or of memory, 2 */
  uint32_t nsource;      /* the file it is from: a copy, since its function may be gone by then */
  char source[128];
  TString *this_, *event, *arg[NARGS];
};

#define VM(h) ((lv_vm *)(uintptr_t)(h))

static Table *slot_table (lua_State *L, int slot) {
  return hvalue(luaH_getnum(hvalue(registry(L)), slot));
}

/* ---- opening ---- */

/* Make this a state with an interface, before anything has run in it. */
uint32_t lv_ui_open (uint64_t h) {
  static const int SLOTS[] = {LV_FRAMES, LV_KIND_METAS, LV_PRIVATE, LV_EVENTS};
  lv_vm *v = VM(h);
  lua_State *L = v->L;
  char name[16];
  int i;
  if (v->ui) return 1;
  if (v->nframes || v->running || (v->part = calloc(1, sizeof *v->part)) == NULL) return 0;
  v->ui = 1;
  for (i = 0; i < 4; i++) { lua_newtable(L); lv_set_slot(L, SLOTS[i]); }
  /* These are in the image, so they stay where they are. */
  v->part->this_ = luaS_newliteral(L, "this");
  v->part->event = luaS_newliteral(L, "event");
  for (i = 0; i < NARGS; i++) { snprintf(name, sizeof name, "arg%d", i + 1); v->part->arg[i] = luaS_new(L, name); }
  return 1;
}

/* ---- widgets as tables ---- */

uint32_t lv_ui_has_class (uint64_t h, uint32_t class) {
  lua_State *L = VM(h)->cur;
  return VM(h)->ui && ttistable(luaH_getnum(slot_table(L, LV_KIND_METAS), (int)class + 1));
}

/* A native with a method's name that some other package answers: the one table it returns is the
   lines of the tooltip, and the interface puts them there. It hears of it too when there is none. */
static int no_lines (lua_State *L) {
  lua_settop(L, 1);
  lua_pushboolean(L, 0);
  return lv_ask(L, LV_UI_LINES);
}

static int lines_native (lua_State *L) {
  int n = lv_native(L);
  if (n < 0) return n;
  if (n != 1 || !lua_istable(L, -1)) {
    if (lua_istable(L, 1) && lua_checkstack(L, 2)) {
      lua_pushcfunction(L, no_lines);
      lua_pushvalue(L, 1);
      lua_call(L, 1, 0);
    }
    return n;
  }
  lua_insert(L, 2);
  lua_settop(L, 2);
  return lv_ask(L, LV_UI_LINES);
}

/* Make the metatable of a class. `chain' has the names of the class and those it inherits from, a
   line each, its own first. All methods go into its one table, so that pairs() lists them and a
   hook in one class doesn't reach another, but a method that two classes share is one function.
   Natives from `own' on belong to others. */
void lv_ui_class (uint64_t h, uint32_t class, const uint8_t *chain, size_t n, uint32_t own) {
  lv_vm *v = VM(h);
  lua_State *L = v->cur;
  const lv_image *g = v->image;
  const char *p = (const char *)chain, *end = p + n;
  int base = lua_gettop(L);
  if (!v->ui || !lua_checkstack(L, 8)) return;
  lua_createtable(L, 0, 1);          /* base + 1: the metatable */
  lua_createtable(L, 0, 120);        /* base + 2: the methods */
  lv_slot(L, LV_EVENTS);             /* base + 3: the closures */
  while (p < end) {
    const char *stop = memchr(p, '\n', (size_t)(end - p));
    size_t len = (size_t)((stop ? stop : end) - p);
    uint32_t i;
    for (i = g->nentries; i-- > 0 && g->entries[i].in == LV_LIBS; ) {
      const lv_entry *e = &g->entries[i];
      const char *s = getstr(e->name);
      size_t m = e->name->tsv.len;
      if (e->kind != LV_NATIVE || m <= len + 1 || s[len] != ':' || memcmp(s, p, len) != 0) continue;
      lua_pushlstring(L, s + len + 1, m - len - 1);
      lua_pushvalue(L, -1);
      lua_rawget(L, base + 2);
      if (!lua_isnil(L, -1)) { lua_pop(L, 2); continue; }
      lua_pop(L, 1);
      lua_rawgeti(L, base + 3, (int)e->id + 1);
      if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_pushlightuserdata(L, (void *)(uintptr_t)e->id);
        lua_pushcclosure(L, e->id < own ? lv_native : lines_native, 1);
        lua_pushvalue(L, -1);
        lua_rawseti(L, base + 3, (int)e->id + 1);
      }
      lua_rawset(L, base + 2);
    }
    p += len + 1;
  }
  lua_settop(L, base + 2);
  lua_setfield(L, base + 1, "__index");
  lv_slot(L, LV_KIND_METAS);
  lua_insert(L, base + 1);
  lua_rawseti(L, base + 1, (int)class + 1);
  lua_settop(L, base);
}

/* Push the table with the methods of a class, or nil when it isn't made. */
void lv_ui_methods (uint64_t h, uint32_t class) {
  lua_State *L = VM(h)->cur;
  const TValue *o;
  if (!VM(h)->ui || VM(h)->overflow || !lua_checkstack(L, 4)) return;
  o = luaH_getnum(slot_table(L, LV_KIND_METAS), (int)class + 1);
  if (ttistable(o)) o = luaH_getstr(hvalue(o), luaS_newliteral(L, "__index"));
  setobj2s(L, L->top, o);
  incr_top(L);
}

/* The handle at t[0] of the value at i. 0 when it is no table, 1 when it is one without a handle:
   no widget has that number. */
uint32_t lv_ui_self (uint64_t h, int32_t i) {
  lua_State *L = VM(h)->cur;
  const TValue *o;
  if (i <= 0 || i > lua_gettop(L) || !ttistable(o = L->base + (i - 1))) return 0;
  o = luaH_getnum(hvalue(o), 0);
  return ttislightuserdata(o) ? (uint32_t)(uintptr_t)pvalue(o) : 1;
}

/* Push the table of a widget, which is made when somebody first asks for it. */
static void push_widget (lua_State *L, uint32_t handle, uint32_t class) {
  int index = (int)(handle & 0xffffff);
  const TValue *o = luaH_getnum(slot_table(L, LV_FRAMES), index);
  Table *t;
  if (ttistable(o)) { setobj2s(L, L->top, o); incr_top(L); return; }
  lua_createtable(L, 0, 1);
  t = hvalue(L->top - 1);
  setpvalue(luaH_setnum(L, t, 0), (void *)(uintptr_t)handle);
  o = luaH_getnum(slot_table(L, LV_KIND_METAS), (int)class + 1);
  if (ttistable(o)) { t->metatable = hvalue(o); luaC_objbarriert(L, t, hvalue(o)); }
  setobj2t(L, luaH_setnum(L, slot_table(L, LV_FRAMES), index), L->top - 1);
  luaC_barriert(L, slot_table(L, LV_FRAMES), L->top - 1);
}

static int room (lv_vm *v) {
  if (v->overflow || !lua_checkstack(v->cur, 4)) { v->overflow = v->running; return 0; }
  return 1;
}

void lv_ui_push (uint64_t h, uint32_t handle, uint32_t class) {
  if (VM(h)->ui && room(VM(h))) push_widget(VM(h)->cur, handle, class);
}

/* A widget has gone, and its index may be used again. */
void lv_ui_forget (uint64_t h, uint32_t handle) {
  lua_State *L = VM(h)->cur;
  const TValue *o = luaH_getnum(slot_table(L, LV_FRAMES), (int)(handle & 0xffffff));
  if (o != luaO_nilobject) setnilvalue((TValue *)o);
}

/* ---- the shelf ---- */

/* Keep the value at i. Its place is never 0, and a nil has none. */
uint32_t lv_ui_keep (uint64_t h, int32_t i) {
  lv_vm *v = VM(h);
  lua_State *L = v->cur;
  uint32_t at;
  if (lua_isnoneornil(L, i) || !room(v)) return 0;
  lua_pushvalue(L, i);
  lv_slot(L, LV_PRIVATE);
  if ((at = v->part->free) != 0) {
    lua_rawgeti(L, -1, (int)at);
    v->part->free = (uint32_t)lua_tointeger(L, -1);
    lua_pop(L, 1);
  }
  else at = ++v->part->shelved;
  lua_insert(L, -2);
  lua_rawseti(L, -2, (int)at);
  lua_pop(L, 1);
  return at;
}

void lv_ui_kept (uint64_t h, uint32_t at) {
  lv_vm *v = VM(h);
  if (!room(v)) return;
  if (at == 0) { lua_pushnil(v->cur); return; }
  setobj2s(v->cur, v->cur->top, luaH_getnum(slot_table(v->cur, LV_PRIVATE), (int)at));
  incr_top(v->cur);
}

void lv_ui_drop (uint64_t h, uint32_t at) {
  lv_vm *v = VM(h);
  if (at == 0) return;
  setnvalue(luaH_setnum(v->cur, slot_table(v->cur, LV_PRIVATE), (int)at), (lua_Number)v->part->free);
  v->part->free = at;
}

/* ---- code ---- */

/* A function over that code, whose globals are _G's whoever is running. */
static void push_code (lua_State *L, Proto *p) {
  Closure *c = luaF_newLclosure(L, 0, slot_table(L, LV_GLOBALS));
  c->l.p = p;
  setclvalue(L, L->top, c);
  incr_top(L);
}

/* `return function(self) .. end' stands for the function in it, which is made without running
   anything. It must use nothing from outside but globals. */
static int inner (lua_State *L) {
  Proto *p = clvalue(L->top - 1)->l.p;
  if (p->sizep != 1 || p->p[0]->nups != 0) return 0;
  push_code(L, p->p[0]);
  lua_remove(L, -2);
  return 1;
}

/* Push chunk n of the image. */
uint32_t lv_ui_code (uint64_t h, uint32_t n, uint32_t in) {
  lv_vm *v = VM(h);
  lua_State *L = v->cur;
  if (!room(v)) return 0;
  if (n >= v->image->nchunks || v->image->chunks[n].code == NULL) { lua_pushnil(L); return 0; }
  push_code(L, v->image->chunks[n].code);
  if (in && !inner(L)) { lua_pop(L, 1); lua_pushnil(L); return 0; }
  return 1;
}

/* Compile a text for this state alone. Pushes the function, or why there is none. */
uint32_t lv_ui_compile (uint64_t h, const uint8_t *name, size_t nname, const uint8_t *s, size_t n, uint32_t in) {
  lv_vm *v = VM(h);
  lua_State *L = v->cur;
  int ok;
  if (!room(v)) return 0;
  lua_pushlstring(L, nname ? (const char *)name : "", nname);
  lv_add(L, (unsigned long)n);
  ok = lv_load_text(L, "", n ? (const char *)s : "", n, lua_tostring(L, -1)) == 0;
  lua_remove(L, -2);
  if (ok && in && !inner(L)) { lua_pop(L, 1); lua_pushliteral(L, "not one function"); ok = 0; }
  return (uint32_t)ok;
}

/* What HookScript leaves: the old handler, then the hook, which isn't reached when the first fails. */
static int both (lua_State *L) {
  int i, k, n = lua_gettop(L);
  luaL_checkstack(L, n + 2, "HookScript");
  for (k = 1; k <= 2; k++) {
    lua_pushvalue(L, lua_upvalueindex(k));
    for (i = 1; i <= n; i++) lua_pushvalue(L, i);
    lua_call(L, n, 0);
  }
  return 0;
}

/* Two functions on top become one that calls the lower and then the upper. */
void lv_ui_both (uint64_t h) {
  lua_State *L = VM(h)->cur;
  if (lua_gettop(L) >= 2) lua_pushcclosure(L, both, 2);
}

/* ---- names in _G ---- */

/* Is the metatable of _G still ours? If not, nobody would ask us for a name. */
static int names_can_wait (lua_State *L) {
  const TValue *o = luaH_getnum(hvalue(registry(L)), LV_GLOBAL_META);
  return ttistable(o) && slot_table(L, LV_GLOBALS)->metatable == hvalue(o);
}

/* The string of this text if there is one already, NULL if not: then no table has it as a key. This
   is luaS_newlstr without its last step, since 20,000 names of the stock interface would else each
   leave a string behind. */
static TString *known (lua_State *L, const char *s, size_t n) {
  unsigned int h = (unsigned int)n;
  size_t step = (n >> 5) + 1, i;
  GCObject *o;
  for (i = n; i >= step; i -= step) h ^= (h << 5) + (h >> 2) + (unsigned char)s[i - 1];
  for (o = G(L)->strt.hash[lmod(h, G(L)->strt.size)]; o != NULL; o = o->gch.next) {
    TString *t = rawgco2ts(o);
    if (t->tsv.len == n && memcmp(s, getstr(t), n) == 0) return isdead(G(L), o) ? NULL : t;
  }
  return G(L)->frozen ? lv_frozen_string(G(L)->frozen, s, n, h) : NULL;
}

/* 1: _G has something under this name. 0: it hasn't. 2: it hasn't, and must be told at once. */
uint32_t lv_ui_taken (uint64_t h, const uint8_t *s, size_t n) {
  lv_vm *v = VM(h);
  lua_State *L = v->cur;
  TString *name = known(L, n ? (const char *)s : "", n);
  if (name) {
    int i = lv_find_global(v->image, name);
    if (i >= 0 && i < (int)v->image->nglobals && !((v->given[i / 32] >> (i % 32)) & 1)) return 1;
    if (!ttisnil(luaH_getstr(slot_table(L, LV_GLOBALS), name))) return 1;
  }
  return names_can_wait(L) ? 0 : 2;
}

/* Push _G[name] as it is, nil for nothing. */
void lv_ui_global_raw (uint64_t h, const uint8_t *s, size_t n) {
  lv_vm *v = VM(h);
  lua_State *L = v->cur;
  TString *name;
  if (!room(v)) return;
  name = known(L, n ? (const char *)s : "", n);
  setobj2s(L, L->top, name ? luaH_getstr(slot_table(L, LV_GLOBALS), name) : luaO_nilobject);
  incr_top(L);
}

/* _G[name] = the value on top, which goes. */
void lv_ui_name (uint64_t h, const uint8_t *s, size_t n) {
  lua_State *L = VM(h)->cur;
  if (lua_gettop(L) == 0 || !room(VM(h))) return;
  lua_pushlstring(L, n ? (const char *)s : "", n);
  lua_insert(L, -2);
  lv_slot(L, LV_GLOBALS);
  lua_insert(L, -3);
  lua_rawset(L, -3);
  lua_pop(L, 1);
}

/* The key at stack index i isn't in _G. If it names a widget, put that there and push it. */
int lv_ui_global (lua_State *L, int i) {
  int top = lua_gettop(L);
  if (lua_type(L, i) != LUA_TSTRING) return 0;
  luaL_checkstack(L, 8, "names");
  lua_pushvalue(L, i);
  if (lv_ask(L, LV_UI_NAME) == 0) { lua_settop(L, top); return 0; }
  lua_replace(L, top + 1);
  lua_settop(L, top + 1);
  lv_slot(L, LV_GLOBALS);
  lua_pushvalue(L, i);
  lua_pushvalue(L, top + 1);
  lua_rawset(L, -3);
  lua_settop(L, top + 1);
  return 1;
}

/* Somebody puts a value of their own under that key: it no longer names a widget. */
void lv_ui_ungive (lua_State *L, int i) {
  int top = lua_gettop(L);
  if (lua_type(L, i) != LUA_TSTRING) return;
  luaL_checkstack(L, 8, "names");
  lua_pushvalue(L, i);
  lv_ask(L, LV_UI_TAKE);
  lua_settop(L, top);
}

/* Put every name that still waits into _G: somebody is about to walk through it. */
void lv_ui_give_all (lua_State *L) {
  int top = lua_gettop(L);
  luaL_checkstack(L, 8, "names");
  lv_slot(L, LV_GLOBALS);
  while (lv_ask(L, LV_UI_NEXT) == 2) {  /* a name and its widget */
    lua_rawset(L, top + 1);
    lua_settop(L, top + 1);
  }
  lua_settop(L, top);
}

/* ---- running what is to do ---- */

/* Called by Blood at the end of a native: run the steps above `base' when it has returned. */
void lv_ui_due (uint64_t h, uint32_t base) { if (VM(h)->ui) VM(h)->part->due = base + 1; }

/* Which steps this loop is to run. */
uint32_t lv_ui_base (uint64_t h) { return VM(h)->ui ? VM(h)->part->base : 0; }

/* Push the function from place `at' of the shelf, and its widget unless handle is 0. */
void lv_ui_call (uint64_t h, uint32_t at, uint32_t handle, uint32_t class, uint32_t how) {
  lv_ui_kept(h, at);
  if (handle) lv_ui_push(h, handle, class);
  VM(h)->part->how = how;
  VM(h)->part->at = at; VM(h)->part->handle = handle;
}
void lv_ui_how (uint64_t h, uint32_t how) { VM(h)->part->how = how; }

/* Take the value at stack index i out. Nothing when there is none. */
void lv_ui_remove (uint64_t h, int32_t i) {
  lua_State *L = VM(h)->cur;
  if (i > 0 && i <= lua_gettop(L)) lua_remove(L, i);
}

/* What the last LV_UI_FAILED is about: 1 the budget, 2 memory, and nothing the second time. */
uint32_t lv_ui_failed (uint64_t h) { uint32_t why = VM(h)->part->failed; VM(h)->part->failed = 0; return why; }
uint64_t lv_ui_failed_at (uint64_t h) { return (uint64_t)VM(h)->part->at << 32 | VM(h)->part->handle; }
uint64_t lv_ui_failed_in (uint64_t h, uint8_t *to, size_t cap) {
  struct lv_part *p = VM(h)->part;
  size_t n = p->nsource < cap ? p->nsource : cap;
  memcpy(to, p->source, n);
  return n;
}

/* The folder of the addon that a file is in, and how long its name is. NULL when it is the game's own or none. */
static const char *addon_folder (const TString *s, size_t *n) {
  static const char way[] = "interface\\addons\\", own[] = "blizzard_";
  const char *p = getstr(s), *end = p + s->tsv.len, *q;
  size_t i;
  if (p < end && *p == '@') p++;
  if ((size_t)(end - p) < sizeof way) return NULL;
  for (i = 0; i < sizeof way - 1; i++) {
    int c = (unsigned char)p[i];
    if (c == '/') c = '\\';
    if (tolower(c) != way[i]) return NULL;
  }
  p += sizeof way - 1;
  for (q = p; q < end && *q != '\\' && *q != '/'; q++) ;
  if (q == end) return NULL;
  for (i = 0; i < sizeof own - 1 && p + i < q && tolower((unsigned char)p[i]) == own[i]; i++) ;
  if (i == sizeof own - 1) return NULL;
  *n = (size_t)(q - p);
  return p;
}

/* The folder of the innermost addon among the functions that run just now. 0 when only the game's own files, macros
   and code without a file do. */
uint64_t lv_ui_outsider (uint64_t h, uint8_t *to, size_t cap) {
  lua_State *L = VM(h)->cur;
  CallInfo *ci;
  for (ci = L->ci; ci > L->base_ci; ci--) {
    const char *p;
    size_t n;
    lv_add(L, 1);
    if (!f_isLua(ci)) continue;
    p = addon_folder(ci_func(ci)->l.p->source, &n);
    if (p) {
      if (n > cap) n = cap;
      memcpy(to, p, n);
      return n;
    }
  }
  return 0;
}

double lv_ui_now (uint64_t h) { return VM(h)->now; }

/* Count work that Blood did. */
void lv_ui_charge (uint64_t h, uint64_t units) { lv_add(VM(h)->cur, (unsigned long)units); }

static void get_raw (lua_State *L, TString *name) {
  setobj2s(L, L->top, luaH_getstr(slot_table(L, LV_GLOBALS), name));
  incr_top(L);
}

/* _G[name] = the value at stack index i. */
static void set_raw (lua_State *L, TString *name, int i) {
  Table *g = slot_table(L, LV_GLOBALS);
  const TValue *o = luaH_getstr(g, name);
  if (o == luaO_nilobject) {
    if (lua_isnil(L, i)) return;
    o = luaH_setstr(L, g, name);
  }
  setobj2t(L, (TValue *)o, L->base + (i - 1));
  luaC_barriert(L, g, L->base + (i - 1));
}

static TString *arg_name (lua_State *L, lv_vm *v, int i) {
  char name[16];
  if (i <= NARGS) return v->part->arg[i - 1];
  snprintf(name, sizeof name, "arg%d", i);
  return luaS_new(L, name);
}

/* The handler at stack index f ended for want of its budget or of memory. No string is made of it: there may be
   no memory for one. */
static void note_failed (lua_State *L, lv_vm *v, int f, uint32_t why) {
  const TValue *o = L->base + (f - 1);
  const TString *s = ttisfunction(o) && !clvalue(o)->c.isC ? clvalue(o)->l.p->source : NULL;
  size_t n = s == NULL ? 0 : s->tsv.len < sizeof v->part->source ? s->tsv.len : sizeof v->part->source;
  if (n) memcpy(v->part->source, getstr(s), n);
  v->part->nsource = (uint32_t)n;
  v->part->failed = why;
}

/* Call the function at stack index f with what is above it. A widget's handler also gets its
   arguments as the globals this, event and arg1.., which are put back after it. An error is told to
   the seterrorhandler function, kept for the host, and ends only this handler. In an event or a tick
   each handler that isn't called from another has the whole budget. */
static void call (lua_State *L, lv_vm *v, int f, int how) {
  int n = lua_gettop(L) - f, event = (how & HOW_EVENT) != 0, keep = (how & HOW_RESULT) != 0;
  int saved = f + n + 1, k = 0, i, status, alone;
  luaL_checkstack(L, 2 * n + 16, "handler");
  if (!(how & HOW_PLAIN)) {
    k = n - 1 - event;
    get_raw(L, v->part->this_);
    if (event) get_raw(L, v->part->event);
    for (i = 1; i <= k; i++) get_raw(L, arg_name(L, v, i));
    set_raw(L, v->part->this_, f + 1);
    if (event) set_raw(L, v->part->event, f + 2);
    for (i = 1; i <= k; i++) set_raw(L, arg_name(L, v, i), f + 1 + event + i);
  }
  lv_slot(L, LV_HEARD);
  for (i = 0; i <= n; i++) lua_pushvalue(L, f + i);
  alone = v->each_handler && v->depth == 0;
  if (alone) lv_settle(v);
  v->depth++;
  status = lua_pcall(L, n, keep, -n - 2);
  v->depth--;
  if (status != 0) {
    lv_record(L, v);
    if (keep) lua_pushnil(L);
    if (v->stop == LV_BUDGET && alone) v->ran_out = 1;
    if (alone && v->stop == LV_BUDGET) note_failed(L, v, f, 1);
    else if (alone && status == LUA_ERRMEM) note_failed(L, v, f, 2);
  }
  if (!(how & HOW_PLAIN)) {
    set_raw(L, v->part->this_, saved);
    if (event) set_raw(L, v->part->event, saved + 1);
    for (i = 1; i <= k; i++) set_raw(L, arg_name(L, v, i), saved + event + i);
  }
  if (alone) lv_settle(v);
  lv_check(L, v);
  if (keep) { lua_replace(L, f); f++; }
  lua_settop(L, f - 1);
  if (status != 0) lv_feed(L);
}

/* Run the steps above `base'. The arguments of an event are the `nargs' values from stack index 1,
   its name first. */
static void drive (lua_State *L, lv_vm *v, uint32_t base, int nargs) {
  /* A step that raises an event may already have said how its own function is called. */
  int top = lua_gettop(L), n, i, how, was = (int)v->part->how;
  luaL_checkstack(L, LUA_MINSTACK, "handlers");
  for (;;) {
    /* All handlers of one event or tick together have two budgets. The rest is dropped, but what
       the interface itself has to do for it is done. */
    int spent = v->each_handler && v->depth == 0 && v->total / LV_WHOLE_UI >= v->limit;
    uint32_t at, handle;
    v->part->base = base;
    v->part->how = v->part->at = v->part->handle = 0;
    n = lv_ask(L, spent ? LV_UI_CUT : LV_UI_STEP);
    how = (int)v->part->how;
    if (n == 0 && !spent && (how & HOW_MORE)) {
      if (!(v->each_handler && v->depth == 0)) lv_charge(L, 0);
      else if (v->spent > v->limit) lv_settle(v);
      continue;
    }
    if (spent) { v->ran_out = 1; break; }
    if (n == 0) break;
    n = lua_gettop(L) - n;  /* below the function: at most the last one's result */
    while (n > top) { lua_remove(L, top + 1); n--; }
    if (how & HOW_EVENT) {
      luaL_checkstack(L, nargs + 2, "event");
      for (i = 1; i <= nargs; i++) lua_pushvalue(L, i);
    }
    at = v->part->at; handle = v->part->handle;
    call(L, v, top + 1, how);
    if (v->part->failed) {
      v->part->at = at; v->part->handle = handle;
      lv_ask(L, LV_UI_FAILED);
    }
  }
  v->part->how = was;
  lua_settop(L, top);
}

/* After each call of the host in a state with an interface. */
void lv_ui_after (lua_State *L, lv_vm *v, uint32_t id, uint32_t due) {
  if (id != LV_UI_STEP && id != LV_UI_CUT)
    drive(L, v, due - 1, id == LV_UI_EVENT || id == LV_UI_RAISED ? lua_gettop(L) : 0);
}

uint32_t lv_ui_take_due (lv_vm *v) { uint32_t due = v->part->due; v->part->due = 0; return due; }

/* (event, ...), or an empty name for only what the host has written down. An event that a native
   raised is heard before what that native still has to do. */
int lv_ui_event (lua_State *L) {
  lv_vm *v = lv_of(L);
  lv_ask(L, L == v->L && L->ci == L->base_ci + 1 ? LV_UI_EVENT : LV_UI_RAISED);
  return 0;
}

/* (elapsed) */
int lv_ui_tick (lua_State *L) { lv_ask(L, LV_UI_TICK); return 0; }

void lv_ui_close (lv_vm *v) { free(v->part); v->part = NULL; v->ui = 0; }
