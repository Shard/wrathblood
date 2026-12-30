/* The frozen block: every name, constant string and compiled library function that all states
   have in common, built once and then never written again.

   Stock Lua compiles a library into each state. Here the prototypes, their constants and every
   string they mention live in one read-only mapping. A state makes only its own closures and
   tables over them, and still has its own heap, collector and memory cap. It works because a
   string of a given text must have one address inside a state, and luaS_newlstr asks this block
   before it makes a new one; and because the collector passes over anything that isn't white. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "luavm.h"
#include "lfunc.h"
#include "lgc.h"
#include "lstring.h"
#include "ltable.h"

#define FROZEN_MARK cast_byte(bitmask(BLACKBIT) | bitmask(FIXEDBIT))

/* `pack` keeps nil results countable, as wrathplus-agent/src/lua.rs does with the same text. */
static const char PACK[] =
  "local f = ... local function pack(...) return { n = select('#', ...), ... } end return pack(f())";

typedef struct arena { struct arena *next; size_t n, cap; } arena;

typedef struct builder {
  lv_vm vm;                     /* first: lv_of() finds it from the builder's state */
  arena *arena;
  size_t taken;
  lv_entry *entries; uint32_t n, cap;
  lv_chunk *chunks; uint32_t nchunks;
  uint32_t nnatives;
  lua_CFunction str_format;
  char error[512];
  /* freezing */
  char *at, *end;
  int full;
} builder;

static const char *const LIB_NAMES[LV_LIBS] = {"", "string", "table", "math", "coroutine", "bit"};

/* The builder's memory is dropped as one, so nothing is ever freed. */
static void *arena_alloc (void *ud, void *p, size_t o, size_t n) {
  builder *b = ud;
  arena *a = b->arena;
  char *q;
  if (n == 0) return NULL;
  if (n <= o) return p;
  n = (n + 15) & ~(size_t)15;
  if (a == NULL || a->cap - a->n < n) {
    size_t cap = n > (1u << 20) ? n : (1u << 20);
    a = malloc(sizeof(arena) + cap);
    if (a == NULL) return NULL;
    a->next = b->arena; a->n = 0; a->cap = cap;
    b->arena = a;
  }
  q = (char *)(a + 1) + a->n;
  a->n += n;
  b->taken += n;
  if (o) memcpy(q, p, o);
  return q;
}

static void arena_drop (builder *b) {
  while (b->arena) { arena *next = b->arena->next; free(b->arena); b->arena = next; }
}

/* ---- collecting names ---- */

static TString *keep (builder *b, lua_State *L, const char *s, size_t n) {
  TString *ts;
  lua_getfield(L, LUA_REGISTRYINDEX, "keep");
  lua_pushlstring(L, s, n);
  ts = rawtsvalue(L->top - 1);
  lua_pushboolean(L, 1);
  lua_rawset(L, -3);
  lua_pop(L, 1);
  (void)b;
  return ts;
}

static lv_entry *add (builder *b, lua_State *L, int in, const char *name, size_t n) {
  lv_entry *e;
  if (b->n == b->cap) {
    uint32_t cap = b->cap ? b->cap * 2 : 256;
    lv_entry *more = realloc(b->entries, cap * sizeof(lv_entry));
    if (more == NULL) luaL_error(L, "not enough memory");
    b->entries = more; b->cap = cap;
  }
  e = &b->entries[b->n];
  memset(e, 0, sizeof *e);
  e->name = keep(b, L, name, n);
  e->in = (uint8_t)in;
  b->n++;
  return e;
}

static int has (builder *b, int in, const TString *name) {
  uint32_t i;
  for (i = 0; i < b->n; i++) if (b->entries[i].in == in && b->entries[i].name == name) return 1;
  return 0;
}

struct names { builder *b; const char *p; size_t n; };

/* One name a line. The line's number is the native's number; an empty line leaves a gap. */
static int do_names (lua_State *L) {
  struct names *a = lua_touserdata(L, 1);
  const char *p = a->p, *end = a->p + a->n;
  while (p < end) {
    const char *stop = memchr(p, '\n', (size_t)(end - p));
    size_t n = (size_t)((stop ? stop : end) - p);
    /* "GameTooltip:SetBagItem" is a method of that frame type; any other name is a global. */
    int in = memchr(p, ':', n) ? LV_LIBS : LV_IN_GLOBALS;
    if (n > 0 && !has(a->b, in, keep(a->b, L, p, n))) {
      lv_entry *e = add(a->b, L, in, p, n);
      e->kind = LV_NATIVE;
      e->id = a->b->nnatives;
    }
    a->b->nnatives++;
    p += n + 1;
  }
  return 0;
}

struct texts { builder *b; const uint8_t *p; size_t n; };

/* Globals that are texts: the length of a name and of its text, four bytes each, and then both. One that is
   there already stays, and of two with one name the later one counts, as if a file had set them in turn. */
static int do_texts (lua_State *L) {
  struct texts *a = lua_touserdata(L, 1);
  builder *b = a->b;
  size_t at = 0;
  uint32_t from = b->n, i;
  lua_newtable(L);                   /* 2: names that are taken, by the number of their entry */
  for (i = 0; i < from; i++) {
    if (b->entries[i].in != LV_IN_GLOBALS) continue;
    lua_pushlstring(L, getstr(b->entries[i].name), b->entries[i].name->tsv.len);
    lua_pushnumber(L, i);
    lua_rawset(L, 2);
  }
  while (at + 8 <= a->n) {
    uint32_t name, text;
    lv_entry *e;
    memcpy(&name, a->p + at, 4); memcpy(&text, a->p + at + 4, 4);
    at += 8;
    if (name > a->n - at || text > a->n - at - name) return luaL_error(L, "bad texts");
    lua_pushlstring(L, (const char *)a->p + at, name);
    lua_pushvalue(L, -1);
    lua_rawget(L, 2);
    if (lua_isnil(L, -1)) {
      e = add(b, L, LV_IN_GLOBALS, (const char *)a->p + at, name);
      e->kind = LV_TEXT;
      lua_pushvalue(L, -2);
      lua_pushnumber(L, b->n - 1);
      lua_rawset(L, 2);
    }
    else e = (uint32_t)lua_tonumber(L, -1) >= from ? &b->entries[(uint32_t)lua_tonumber(L, -1)] : NULL;
    if (e) { TString *t = keep(b, L, (const char *)a->p + at + name, text); b->entries[e - b->entries].text = t; }
    lua_settop(L, 2);
    at += (size_t)name + text;
  }
  return 0;
}

static void override (lua_State *L, const lv_fn *f) {
  for (; f->name; f++) {
    if (f->fn) lua_pushcfunction(L, f->fn); else lua_pushnil(L);
    lua_setfield(L, -2, f->name);
  }
}

/* Every function and number of the table on top becomes an entry. */
static void take (builder *b, lua_State *L, int in) {
  lua_pushnil(L);
  while (lua_next(L, -2)) {
    size_t n;
    const char *name;
    if (lua_type(L, -2) == LUA_TSTRING && (lua_isfunction(L, -1) || lua_type(L, -1) == LUA_TNUMBER)) {
      name = lua_tolstring(L, -2, &n);
      if (!has(b, in, rawtsvalue(L->top - 2))) {
        lv_entry *e = add(b, L, in, name, n);
        if (lua_isfunction(L, -1)) { e->kind = LV_FN; e->fn = lua_tocfunction(L, -1); }
        else { e->kind = LV_NUMBER; e->num = lua_tonumber(L, -1); }
      }
    }
    lua_pop(L, 1);
  }
}

static int do_stock (lua_State *L) {
  static const lua_CFunction OPEN[] = {luaopen_base, luaopen_string, luaopen_table, luaopen_math};
  builder *b = lua_touserdata(L, 1);
  const lv_fn *f;
  int i;
  for (i = 0; i < 4; i++) { lua_pushcfunction(L, OPEN[i]); lua_call(L, 0, 0); }
  lua_newtable(L);
  lua_setglobal(L, "bit");
  lua_getglobal(L, "string");
  lua_getfield(L, -1, "format");
  b->str_format = lua_tocfunction(L, -1);
  lua_settop(L, 1);

  lua_getglobal(L, "string"); override(L, lv_string_fns); take(b, L, LV_IN_STRING);
  lua_getglobal(L, "table"); override(L, lv_table_fns); take(b, L, LV_IN_TABLE);
  lua_getglobal(L, "math"); override(L, lv_math_fns); take(b, L, LV_IN_MATH);
  lua_getglobal(L, "coroutine"); override(L, lv_co_fns); take(b, L, LV_IN_COROUTINE);
  lua_getglobal(L, "bit"); override(L, lv_bit_fns); take(b, L, LV_IN_BIT);
  lua_settop(L, 1);

  lua_pushvalue(L, LUA_GLOBALSINDEX); override(L, lv_base_fns); take(b, L, LV_IN_GLOBALS);
  for (i = 0; lv_aliases[i][0]; i++) {
    TString *name = keep(b, L, lv_aliases[i][0], strlen(lv_aliases[i][0]));
    int lib = 1;
    lv_entry *e;
    if (has(b, LV_IN_GLOBALS, name)) continue;
    while (strcmp(LIB_NAMES[lib], lv_aliases[i][1]) != 0) lib++;
    e = add(b, L, LV_IN_GLOBALS, lv_aliases[i][0], strlen(lv_aliases[i][0]));
    e->kind = LV_ALIAS;
    e->of = (uint8_t)lib;
    b->entries[b->n - 1].text = keep(b, L, lv_aliases[i][2], strlen(lv_aliases[i][2]));
  }
  for (f = lv_env_fns; f->name; f++) {
    lv_entry *e;
    if (has(b, LV_IN_GLOBALS, keep(b, L, f->name, strlen(f->name)))) continue;
    e = add(b, L, LV_IN_GLOBALS, f->name, strlen(f->name));
    e->kind = LV_ENV_FN; e->fn = f->fn;
  }
  for (i = 1; i < LV_LIBS; i++) {
    lv_entry *e = add(b, L, LV_IN_GLOBALS, LIB_NAMES[i], strlen(LIB_NAMES[i]));
    e->kind = LV_LIB; e->id = (uint32_t)i;
  }
  add(b, L, LV_IN_GLOBALS, "_G", 2)->kind = LV_SELF;
  { lv_entry *e = add(b, L, LV_IN_GLOBALS, "PI", 2); e->kind = LV_NUMBER; e->num = 3.14159265358979323846; }
  add(b, L, LV_IN_GLOBALS, "_VERSION", 8)->kind = LV_TEXT;
  b->entries[b->n - 1].text = keep(b, L, LUA_VERSION, strlen(LUA_VERSION));
  /* Strings the shim itself pushes on hot paths. */
  { static const char *const HOT[] = {"this", "event", "arg1", "arg2", "arg3", "arg4", "arg5", "arg6",
      "arg7", "arg8", "arg9", "arg10", "arg11", "arg12", "arg13", "arg14", "arg15", "arg16", "arg17",
      "arg18", "arg19", "arg20", "OnUpdate", "OnEvent", "OnShow", "OnHide", "__index", "__newindex",
      "__mode", "__tostring", "__metatable", "__wp_loaded", "print", "Agent", "port_call", "stop", "n",
      "not enough memory", "nil", "true", "false", "number", "string", "table", "function", "boolean",
      "userdata", "thread", "", "=agent", NULL};
    for (i = 0; HOT[i]; i++) keep(b, L, HOT[i], strlen(HOT[i])); }
  for (i = 0; i < LV_COLUMNS; i++) keep(b, L, lv_column_name(i), strlen(lv_column_name(i)));
  return 0;
}

struct code { builder *b; const char *name, *global, *src; size_t nname, nglobal, nsrc; int share; };

static int do_chunk (lua_State *L) {
  struct code *a = lua_touserdata(L, 1);
  builder *b = a->b;
  lv_chunk *c, *more = realloc(b->chunks, (b->nchunks + 1) * sizeof(lv_chunk));
  if (more == NULL) return luaL_error(L, "not enough memory");
  b->chunks = more;
  c = &b->chunks[b->nchunks];
  memset(c, 0, sizeof *c);
  c->name = keep(b, L, a->name, a->nname);
  if (a->nglobal) c->global = keep(b, L, a->global, a->nglobal);
  if (a->nsrc && a->src[0] == LUA_SIGNATURE[0]) return luaL_error(L, "%s", "attempt to load a binary chunk (mode is 't')");
  /* A name that already says where the code is from stays as it is: "@Interface\\..", "*:OnLoad", and
     any other of which the caller says so. */
  if ((a->share & 2) || (a->nname && strchr("@*=", a->name[0]))) lua_pushstring(L, getstr(c->name));
  else lua_pushfstring(L, "@agent/%s.lua", getstr(c->name));
  if (luaL_loadbuffer(L, a->src, a->nsrc, lua_tostring(L, -1)) != 0) return lua_error(L);
  if (a->share) {
    c->code = clvalue(L->top - 1)->l.p;
    lua_pushfstring(L, "chunk %d", (int)b->nchunks);
    lua_insert(L, -2);
    lua_rawset(L, LUA_REGISTRYINDEX);
  }
  else c->source = keep(b, L, a->src, a->nsrc);
  b->nchunks++;
  return 0;
}

static int do_pack (lua_State *L) {
  builder *b = lua_touserdata(L, 1);
  (void)b;
  if (luaL_loadbuffer(L, PACK, sizeof PACK - 1, "=agent") != 0) return lua_error(L);
  lua_setfield(L, LUA_REGISTRYINDEX, "pack");
  lua_gc(L, LUA_GCCOLLECT, 0);
  lua_gc(L, LUA_GCCOLLECT, 0);
  return 0;
}

static int run (builder *b, lua_CFunction f, void *arg) {
  lua_State *L = b->vm.L;
  if (lua_cpcall(L, f, arg) == 0) return 0;
  snprintf(b->error, sizeof b->error, "%s", lua_tostring(L, -1) ? lua_tostring(L, -1) : "error");
  lua_settop(L, 0);
  return LV_ERROR;
}

/* ---- freezing ---- */

static void *take_room (builder *b, size_t n) {
  char *p = b->at;
  n = (n + 7) & ~(size_t)7;
  if ((size_t)(b->end - p) < n) { b->full = 1; return NULL; }
  b->at += n;
  return p;
}

/* Where the string `s` of the builder went. freeze_strings() left the new address in `next'. */
#define moved(s) ((s) ? cast(TString *, (s)->tsv.next) : NULL)

static int freeze_strings (builder *b, lv_image *g) {
  stringtable *t = &G(b->vm.L)->strt;
  uint32_t size = 64, i;
  while (size < t->nuse) size <<= 1;
  g->nstrings = t->nuse;
  g->mask = size - 1;
  g->hash = take_room(b, size * sizeof(TString *));
  if (g->hash == NULL) return 0;
  memset(g->hash, 0, size * sizeof(TString *));
  for (i = 0; i < (uint32_t)t->size; i++) {
    GCObject *o = t->hash[i];
    while (o) {
      TString *old = rawgco2ts(o), *new = take_room(b, sizestring(&old->tsv));
      TString **slot;
      if (new == NULL) return 0;
      o = o->gch.next;
      memcpy(new, old, sizestring(&old->tsv));
      new->tsv.marked = FROZEN_MARK;
      slot = &g->hash[new->tsv.hash & g->mask];
      new->tsv.next = cast(GCObject *, *slot);
      *slot = new;
      old->tsv.next = cast(GCObject *, new);
    }
  }
  return 1;
}

static void *copy_of (builder *b, const void *from, size_t n) {
  void *p;
  if (n == 0) return NULL;
  p = take_room(b, n);
  if (p) memcpy(p, from, n);
  return p;
}

static Proto *freeze_code (builder *b, const Proto *f) {
  Proto *p = copy_of(b, f, sizeof(Proto));
  int i;
  if (p == NULL) return NULL;
  p->next = NULL; p->gclist = NULL; p->marked = FROZEN_MARK;
  p->source = moved(f->source);
  p->code = copy_of(b, f->code, (size_t)f->sizecode * sizeof(Instruction));
  p->lineinfo = copy_of(b, f->lineinfo, (size_t)f->sizelineinfo * sizeof(int));
  p->k = copy_of(b, f->k, (size_t)f->sizek * sizeof(TValue));
  p->locvars = copy_of(b, f->locvars, (size_t)f->sizelocvars * sizeof(LocVar));
  p->upvalues = copy_of(b, f->upvalues, (size_t)f->sizeupvalues * sizeof(TString *));
  p->p = copy_of(b, f->p, (size_t)f->sizep * sizeof(Proto *));
  for (i = 0; p->k && i < f->sizek; i++)
    if (ttisstring(&f->k[i])) p->k[i].value.gc = cast(GCObject *, moved(rawtsvalue(&f->k[i])));
  for (i = 0; p->locvars && i < f->sizelocvars; i++) p->locvars[i].varname = moved(f->locvars[i].varname);
  for (i = 0; p->upvalues && i < f->sizeupvalues; i++) p->upvalues[i] = moved(f->upvalues[i]);
  for (i = 0; p->p && i < f->sizep; i++) if ((p->p[i] = freeze_code(b, f->p[i])) == NULL) return NULL;
  return p;
}

static uint32_t spread (const TString *s) { return (uint32_t)(((uintptr_t)s >> 3) * 0x9e3779b1u); }

static int by_place (const void *x, const void *y) {
  const lv_entry *a = x, *b = y;
  return (a->in > b->in) - (a->in < b->in);
}

static int freeze_entries (builder *b, lv_image *g) {
  uint32_t i, size = 64;
  qsort(b->entries, b->n, sizeof(lv_entry), by_place);
  g->nentries = b->n;
  g->nnatives = b->nnatives;
  g->entries = copy_of(b, b->entries, b->n * sizeof(lv_entry));
  while (size < b->n * 2) size <<= 1;
  g->find_mask = size - 1;
  g->find = take_room(b, size * sizeof(int32_t));
  if (g->entries == NULL || g->find == NULL) return 0;
  memset(g->find, 0xff, size * sizeof(int32_t));
  for (i = 0; i < g->nentries; i++) {
    lv_entry *e = &g->entries[i];
    e->name = moved(e->name);
    e->text = moved(e->text);
    if (e->in < LV_LIBS) { if (g->count[e->in]++ == 0) g->first[e->in] = i; }
    if (e->in == LV_IN_GLOBALS || e->in == LV_LIBS) {
      uint32_t h = spread(e->name) & g->find_mask;
      while (g->find[h] >= 0) h = (h + 1) & g->find_mask;
      g->find[h] = (int32_t)i;
    }
  }
  g->nglobals = g->count[LV_IN_GLOBALS];
  return 1;
}

static Proto *registered_code (lua_State *L, const char *key) {
  Proto *p;
  lua_getfield(L, LUA_REGISTRYINDEX, key);
  p = clvalue(L->top - 1)->l.p;
  lua_pop(L, 1);
  return p;
}

static lv_image *freeze (builder *b, size_t bytes) {
  lua_State *L = b->vm.L;
  lv_image *g = take_room(b, sizeof(lv_image));
  Proto *pack = registered_code(L, "pack");
  uint32_t i;
  char key[32];
  /* Look the shared chunks up before the builder's strings are given away. */
  for (i = 0; i < b->nchunks; i++)
    if (b->chunks[i].code) { snprintf(key, sizeof key, "chunk %d", (int)i); b->chunks[i].code = registered_code(L, key); }
  memset(g, 0, sizeof *g);
  g->bytes = bytes;
  g->str_format = b->str_format;
  for (i = 0; i < LV_COLUMNS; i++) g->columns[i] = luaS_new(L, lv_column_name((int)i));
  if (!freeze_strings(b, g) || !freeze_entries(b, g)) return NULL;
  for (i = 0; i < LV_COLUMNS; i++) g->columns[i] = moved(g->columns[i]);
  if (!lv_find_columns(g)) return NULL;
  if ((g->pack = freeze_code(b, pack)) == NULL) return NULL;
  g->nchunks = b->nchunks;
  g->chunks = b->nchunks ? copy_of(b, b->chunks, b->nchunks * sizeof(lv_chunk)) : NULL;
  for (i = 0; i < b->nchunks; i++) {
    lv_chunk *c = &g->chunks[i];
    c->name = moved(c->name); c->global = moved(c->global); c->source = moved(c->source);
    if (c->code && (c->code = freeze_code(b, c->code)) == NULL) return NULL;
  }
  return g;
}

/* ---- what Blood calls ---- */

uint64_t lv_image_begin (void) {
  builder *b = calloc(1, sizeof *b);
  if (b == NULL) return 0;
  b->vm.quiet = 1;
  b->vm.L = lua_newstate(arena_alloc, b);
  if (b->vm.L == NULL) { free(b); return 0; }
  b->vm.cur = b->vm.L;
  lua_newtable(b->vm.L);
  lua_setfield(b->vm.L, LUA_REGISTRYINDEX, "keep");
  return (uint64_t)(uintptr_t)b;
}

int32_t lv_image_names (uint64_t h, const uint8_t *p, size_t n) {
  builder *b = (builder *)(uintptr_t)h;
  struct names a = {b, (const char *)p, n};
  return run(b, do_names, &a);
}

int32_t lv_image_texts (uint64_t h, const uint8_t *p, size_t n) {
  builder *b = (builder *)(uintptr_t)h;
  struct texts a = {b, p, n};
  return run(b, do_texts, &a);
}

int32_t lv_image_chunk (uint64_t h, const uint8_t *name, size_t nname, const uint8_t *global, size_t nglobal,
                        const uint8_t *src, size_t nsrc, uint32_t share) {
  builder *b = (builder *)(uintptr_t)h;
  struct code a = {b, (const char *)name, (const char *)global, nsrc ? (const char *)src : "", nname, nglobal, nsrc, (int)share};
  return run(b, do_chunk, &a);
}

uint64_t lv_image_error (uint64_t h, uint8_t *to, size_t cap) {
  builder *b = (builder *)(uintptr_t)h;
  size_t n = strlen(b->error);
  if (n > cap) n = cap;
  if (n) memcpy(to, b->error, n);
  return n;
}

void lv_image_drop (uint64_t h) {
  builder *b = (builder *)(uintptr_t)h;
  arena_drop(b);
  free(b->entries); free(b->chunks); free(b);
}

/* 0 when there is no memory for it, or a chunk's name is missing. The builder is gone either way. */
uint64_t lv_image_seal (uint64_t h) {
  builder *b = (builder *)(uintptr_t)h;
  lv_image *g = NULL;
  size_t page = (size_t)sysconf(_SC_PAGESIZE), room, used;
  if (run(b, do_stock, b) == 0 && run(b, do_pack, b) == 0) {
    void *map;
    room = b->taken + b->n * 64 + (b->n + G(b->vm.L)->strt.nuse) * 32 + (1u << 16);
    room = (room + page - 1) / page * page;
    map = mmap(NULL, room, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (map != MAP_FAILED) {
      b->at = map; b->end = b->at + room;
      g = freeze(b, 0);
      used = ((size_t)(b->at - (char *)map) + page - 1) / page * page;
      if (used < room) munmap((char *)map + used, room - used);
      if (b->full) g = NULL;
      if (g) g->bytes = used;
      /* From here on a write is a bug, and the machine says so. */
      if (g && mprotect(map, used, PROT_READ) != 0) g = NULL;
      if (g == NULL) munmap(map, used);
    }
  }
  lv_image_drop(h);
  return (uint64_t)(uintptr_t)g;
}

void lv_image_free (uint64_t g) {
  lv_image *im = (lv_image *)(uintptr_t)g;
  munmap(im, im->bytes);
}

uint64_t lv_image_bytes (uint64_t g) { return ((lv_image *)(uintptr_t)g)->bytes; }

/* ---- what the patched Lua and the shim ask ---- */

const struct lv_image *lv_frozen (void *ud) { return ((lv_vm *)ud)->image; }

TString *lv_frozen_string (const lv_image *g, const char *str, size_t l, unsigned int h) {
  TString *s;
  for (s = g->hash[h & g->mask]; s; s = cast(TString *, s->tsv.next))
    if (s->tsv.hash == h && s->tsv.len == l && memcmp(str, getstr(s), l) == 0) return s;
  return NULL;
}

int lv_find_global (const lv_image *g, const TString *name) {
  uint32_t h;
  if ((const char *)name < (const char *)g || (const char *)name >= (const char *)g + g->bytes) return -1;
  for (h = spread(name) & g->find_mask; g->find[h] >= 0; h = (h + 1) & g->find_mask)
    if (g->entries[g->find[h]].name == name) return g->find[h];
  return -1;
}

const lv_entry *lv_entry_of_fn (const lv_image *g, lua_CFunction fn) {
  uint32_t i;
  for (i = 0; i < g->nglobals; i++) if (g->entries[i].fn == fn) return &g->entries[i];
  for (; i < g->nentries; i++) {
    const lv_entry *e = &g->entries[i];
    uint32_t k;
    if (e->in >= LV_LIBS || e->kind != LV_FN || e->fn != fn) continue;
    for (k = 0; k < g->nglobals; k++)  /* people write strsplit, not string.split */
      if (g->entries[k].kind == LV_ALIAS && g->entries[k].of == e->in && g->entries[k].text == e->name) return &g->entries[k];
    return e;
  }
  return NULL;
}
