/* What an agent's code finds in _G, as WrathPlus's sandbox and stdlib leave it for build 12340
   (crates/wrathplus-ui/src/script/{stdlib,stdlib_guards,stdlib_locals,wrath_surface,clock}.rs).

   _G starts empty. A name the frozen block knows is made when something first reads it, and is an
   ordinary field from then on, so a state pays for the functions it uses and not for the two
   thousand it could use. rawget, next, pairs and the metatable functions know about it, so Lua
   code can't tell. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "luavm.h"
#include "ldebug.h"
#include "lgc.h"
#include "lstring.h"
#include "ltable.h"

static int given (const lv_vm *v, int i) { return (v->given[i / 32] >> (i % 32)) & 1; }
static void give_mark (lv_vm *v, int i) { v->given[i / 32] |= 1u << (i % 32); }

int lv_is_globals (lua_State *L, lv_vm *v, int i) {
  int same;
  (void)v;
  if (!lua_istable(L, i)) return 0;
  lv_slot(L, LV_GLOBALS);
  same = lua_rawequal(L, -1, i);
  lua_pop(L, 1);
  return same;
}

/* A function several places must agree on: made once and kept in a registry slot. */
static void pinned (lua_State *L, int slot, lua_CFunction f) {
  lv_slot(L, slot);
  if (lua_isfunction(L, -1)) return;
  lua_pop(L, 1);
  lua_pushcfunction(L, f);
  lua_pushvalue(L, -1);
  lv_set_slot(L, slot);
}

static int b_print (lua_State *L);
static int b_next (lua_State *L);
void lv_print_fn (lua_State *L) { pinned(L, LV_PRINT, b_print); }

static void push_name (lua_State *L, const TString *s) {
  luaL_checkstack(L, 1, "names");
  setsvalue2s(L, L->top, (TString *)s);
  L->top++;
}

/* Push library table k, made on first use. */
static void library (lua_State *L, lv_vm *v, int k) {
  const lv_image *g = v->image;
  uint32_t i;
  lv_slot(L, LV_LIB_TABLES + k);
  if (lua_istable(L, -1)) return;
  lua_pop(L, 1);
  lua_createtable(L, 0, (int)g->count[k]);
  for (i = g->first[k]; i < g->first[k] + g->count[k]; i++) {
    const lv_entry *e = &g->entries[i];
    push_name(L, e->name);
    if (e->kind == LV_NUMBER) lua_pushnumber(L, e->num); else lua_pushcfunction(L, e->fn);
    lua_rawset(L, -3);
  }
  lua_pushvalue(L, -1);
  lv_set_slot(L, LV_LIB_TABLES + k);
}

/* `strfind' is string.find itself, unless somebody has replaced the field since. */
static void alias (lua_State *L, lv_vm *v, const lv_entry *e) {
  const lv_image *g = v->image;
  uint32_t i = g->first[e->of];
  while (g->entries[i].name != e->text) i++;
  library(L, v, e->of);
  push_name(L, e->text);
  lua_rawget(L, -2);
  if (lua_tocfunction(L, -1) != g->entries[i].fn) { lua_pop(L, 1); lua_pushcfunction(L, g->entries[i].fn); }
  lua_remove(L, -2);
}

int lv_give (lua_State *L, lv_vm *v, int i) {
  const lv_entry *e = &v->image->entries[i];
  luaL_checkstack(L, 6, "globals");
  switch (e->kind) {
    case LV_ENV_FN: if (!v->modules) return 0;  /* `require' is not there before the modules are */
      /* fall through */
    case LV_FN:
      if (e->fn == b_print) lv_print_fn(L);
      else if (e->fn == b_next) pinned(L, LV_NEXT, b_next);
      else lua_pushcfunction(L, e->fn);
      break;
    case LV_NATIVE:
      lua_pushlightuserdata(L, (void *)(uintptr_t)e->id);
      lua_pushcclosure(L, lv_native, 1);
      break;
    case LV_LIB: library(L, v, (int)e->id); break;
    case LV_NUMBER: lua_pushnumber(L, e->num); break;
    case LV_TEXT: push_name(L, e->text); break;
    case LV_ALIAS: alias(L, v, e); break;
    default: lv_slot(L, LV_GLOBALS); break;
  }
  give_mark(v, i);
  lv_slot(L, LV_GLOBALS);
  push_name(L, e->name);
  lua_pushvalue(L, -3);
  lua_rawset(L, -3);
  lua_pop(L, 1);
  return 1;
}

void lv_give_all (lua_State *L, lv_vm *v) {
  int i;
  for (i = 0; i < (int)v->image->nglobals; i++) if (!given(v, i) && lv_give(L, v, i)) lua_pop(L, 1);
  if (v->ui) lv_ui_give_all(L);
}

/* The index of the unused global that the value at i names, or -1. */
static int unused (lua_State *L, lv_vm *v, int i) {
  int n;
  if (lua_type(L, i) != LUA_TSTRING) return -1;
  n = lv_find_global(v->image, rawtsvalue(L->base + (i - 1)));
  return n >= 0 && n < (int)v->image->nglobals && !given(v, n) ? n : -1;
}

static int g_index (lua_State *L) {
  lv_vm *v = lv_of(L);
  int i = unused(L, v, 2);
  return i >= 0 ? lv_give(L, v, i) : v->ui ? lv_ui_global(L, 2) : 0;
}

/* A new global. If the agent takes one of our names, ours must not come back. */
static int g_newindex (lua_State *L) {
  lv_vm *v = lv_of(L);
  int i = unused(L, v, 2);
  if (i >= 0) give_mark(v, i); else if (v->ui) lv_ui_ungive(L, 2);
  lua_settop(L, 3);
  lua_rawset(L, 1);
  return 0;
}

/* The first method call on a string: make the library, then point the metatable at it. */
static int s_index (lua_State *L) {
  lv_vm *v = lv_of(L);
  library(L, v, LV_IN_STRING);
  if (lua_getmetatable(L, 1)) {
    lua_pushliteral(L, "__index");
    lua_pushvalue(L, -3);
    lua_rawset(L, -3);
    lua_pop(L, 1);
  }
  lua_pushvalue(L, 2);
  lua_rawget(L, -2);
  return 1;
}

void lv_open_globals (lua_State *L, lv_vm *v) {
  (void)v;
  lua_createtable(L, 0, 2);
  lua_pushcfunction(L, g_index); lua_setfield(L, -2, "__index");
  lua_pushcfunction(L, g_newindex); lua_setfield(L, -2, "__newindex");
  lua_pushvalue(L, -1); lv_set_slot(L, LV_GLOBAL_META);
  lua_setmetatable(L, LUA_GLOBALSINDEX);
  lua_pushliteral(L, "");
  lua_createtable(L, 0, 1);
  lua_pushcfunction(L, s_index); lua_setfield(L, -2, "__index");
  lua_setmetatable(L, -2);
  lua_pop(L, 1);
}

/* ---- tables ---- */

static int b_rawget (lua_State *L) {
  lv_vm *v = lv_of(L);
  luaL_checktype(L, 1, LUA_TTABLE);
  luaL_checkany(L, 2);
  lua_settop(L, 2);
  if (lv_is_globals(L, v, 1)) {
    int i = unused(L, v, 2);
    if (i >= 0) return lv_give(L, v, i) ? 1 : (lua_pushnil(L), 1);
    if (v->ui) { lv_raw_global(L, 2); return 1; }
  }
  lua_rawget(L, 1);
  return 1;
}

void lv_raw_global (lua_State *L, int name) {
  lv_vm *v = lv_of(L);
  int i = unused(L, v, name);
  if (i >= 0) { if (!lv_give(L, v, i)) lua_pushnil(L); return; }
  lv_slot(L, LV_GLOBALS);
  lua_pushvalue(L, name);
  lua_rawget(L, -2);
  lua_remove(L, -2);
  if (v->ui && lua_isnil(L, -1) && lv_ui_global(L, name)) lua_remove(L, -2);
}

static int b_rawset (lua_State *L) {
  lv_vm *v = lv_of(L);
  luaL_checktype(L, 1, LUA_TTABLE);
  luaL_checkany(L, 2);
  luaL_checkany(L, 3);
  lua_settop(L, 3);
  if (lv_is_globals(L, v, 1)) { int i = unused(L, v, 2); if (i >= 0) give_mark(v, i); else if (v->ui) lv_ui_ungive(L, 2); }
  lua_rawset(L, 1);
  return 1;
}

static int b_next (lua_State *L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  lua_settop(L, 2);
  if (lua_isnil(L, 2) && lv_is_globals(L, lv_of(L), 1)) lv_give_all(L, lv_of(L));
  if (lua_next(L, 1)) return 2;
  lua_pushnil(L);
  return 1;
}

static int b_pairs (lua_State *L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  pinned(L, LV_NEXT, b_next);
  lua_pushvalue(L, 1);
  lua_pushnil(L);
  return 3;
}

static int ipairs_step (lua_State *L) {
  int i = luaL_checkint(L, 2);
  luaL_checktype(L, 1, LUA_TTABLE);
  i++;
  lua_pushinteger(L, i);
  lua_rawgeti(L, 1, i);
  return lua_isnil(L, -1) ? 0 : 2;
}

static int b_ipairs (lua_State *L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  pinned(L, LV_IPAIRS, ipairs_step);
  lua_pushvalue(L, 1);
  lua_pushinteger(L, 0);
  return 3;
}

/* Is the metatable on top the one that makes _G lazy? */
static int is_ours (lua_State *L) {
  int same;
  lv_slot(L, LV_GLOBAL_META);
  same = lua_rawequal(L, -1, -2);
  lua_pop(L, 1);
  return same;
}

static int b_getmetatable (lua_State *L) {
  luaL_checkany(L, 1);
  if (lua_type(L, 1) == LUA_TSTRING) {  /* its __index must read as the string table */
    lua_pushliteral(L, "len");
    lua_gettable(L, 1);
  }
  if (!lua_getmetatable(L, 1) || (lv_is_globals(L, lv_of(L), 1) && is_ours(L))) { lua_pushnil(L); return 1; }
  luaL_getmetafield(L, 1, "__metatable");
  return 1;
}

static int b_setmetatable (lua_State *L) {
  int t = lua_type(L, 2);
  luaL_checktype(L, 1, LUA_TTABLE);
  luaL_argcheck(L, t == LUA_TNIL || t == LUA_TTABLE, 2, "nil or table expected");
  if (lv_is_globals(L, lv_of(L), 1) && lua_getmetatable(L, 1)) {
    if (is_ours(L)) lv_give_all(L, lv_of(L));  /* from now on the agent's metatable answers */
    lua_settop(L, 2);
  }
  if (luaL_getmetafield(L, 1, "__metatable")) luaL_error(L, "cannot change a protected metatable");
  lua_settop(L, 2);
  lua_setmetatable(L, 1);
  return 1;
}

static int b_newproxy (lua_State *L) {
  lua_settop(L, 1);
  lua_newuserdata(L, 0);
  if (lua_toboolean(L, 1) == 0) return 1;
  lv_slot(L, LV_PROXIES);  /* a weak table of the metatables made here */
  if (!lua_istable(L, -1)) {
    lua_pop(L, 1);
    lua_createtable(L, 0, 1);
    lua_pushvalue(L, -1); lua_setmetatable(L, -2);
    lua_pushliteral(L, "kv"); lua_setfield(L, -2, "__mode");
    lua_pushvalue(L, -1); lv_set_slot(L, LV_PROXIES);
  }
  if (lua_isboolean(L, 1)) {
    lua_newtable(L);
    lua_pushvalue(L, -1); lua_pushboolean(L, 1); lua_rawset(L, 3);
  }
  else {
    int known = 0;
    if (lua_getmetatable(L, 1)) { lua_rawget(L, 3); known = lua_toboolean(L, -1); lua_pop(L, 1); }
    luaL_argcheck(L, known, 1, "boolean or proxy expected");
    lua_getmetatable(L, 1);
  }
  lua_setmetatable(L, 2);
  lua_settop(L, 2);
  return 1;
}

static int b_wipe (lua_State *L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  lua_settop(L, 1);
  lua_pushnil(L);
  while (lua_next(L, 1)) {
    lua_pop(L, 1);
    lua_pushvalue(L, -1);
    lua_pushnil(L);
    lua_rawset(L, 1);
  }
  lua_settop(L, 1);
  return 1;
}

static int b_getglobal (lua_State *L) { lua_settop(L, 1); lua_gettable(L, LUA_GLOBALSINDEX); return 1; }
static int b_setglobal (lua_State *L) { lua_settop(L, 2); lua_settable(L, LUA_GLOBALSINDEX); return 0; }

/* As stock, but a full collection counts as the work it is. */
static int b_collectgarbage (lua_State *L) {
  static const char *const NAMES[] = {"stop", "restart", "collect", "count", "step", "setpause", "setstepmul", NULL};
  static const int WHAT[] = {LUA_GCSTOP, LUA_GCRESTART, LUA_GCCOLLECT, LUA_GCCOUNT, LUA_GCSTEP, LUA_GCSETPAUSE, LUA_GCSETSTEPMUL};
  int what = WHAT[luaL_checkoption(L, 1, "collect", NAMES)], arg = luaL_optint(L, 2, 0), r;
  if (what == LUA_GCCOLLECT || what == LUA_GCSTEP) lv_charge(L, (unsigned long)(lv_of(L)->used >> 2));
  r = lua_gc(L, what, arg);
  if (what == LUA_GCCOUNT) lua_pushnumber(L, r + (lua_Number)lua_gc(L, LUA_GCCOUNTB, 0) / 1024);
  else if (what == LUA_GCSTEP) lua_pushboolean(L, r);
  else lua_pushnumber(L, r);
  return 1;
}

/* ---- text of a value ---- */

/* As stock tostring, but an address is marked with the state's number: the same function reads
   differently in a new state, which is how agents/mcp tells a reload from tampering. */
static int b_tostring (lua_State *L) {
  luaL_checkany(L, 1);
  if (luaL_callmeta(L, 1, "__tostring")) return 1;
  switch (lua_type(L, 1)) {
    case LUA_TNUMBER: lua_pushstring(L, lua_tostring(L, 1)); break;
    case LUA_TSTRING: lua_pushvalue(L, 1); break;
    case LUA_TBOOLEAN: lua_pushstring(L, lua_toboolean(L, 1) ? "true" : "false"); break;
    case LUA_TNIL: lua_pushliteral(L, "nil"); break;
    default: {
      char s[64];
      lv_add(L, 32);
      unsigned long long p = (unsigned long long)(uintptr_t)lua_topointer(L, 1) ^ ((unsigned long long)lv_of(L)->serial << 48);
      snprintf(s, sizeof s, "%s: 0x%llx", luaL_typename(L, 1), p);
      lua_pushstring(L, s);
      break;
    }
  }
  return 1;
}

static int b_tostringall (lua_State *L) {
  int i, n = lua_gettop(L);
  luaL_checkstack(L, 4, "tostringall");
  for (i = 1; i <= n; i++) {
    lua_pushcfunction(L, b_tostring);
    lua_pushvalue(L, i);
    lua_call(L, 1, 1);
    lua_replace(L, i);
  }
  return n;
}

/* Only a chunk an agent sent has somewhere to print to. Anything else is dropped. */
static int b_print (lua_State *L) {
  lv_vm *v = lv_of(L);
  int i, n = lua_gettop(L);
  size_t from = v->print.n, len = 0;
  if (!v->capture) return 0;
  luaL_checkstack(L, 3, "print");
  lv_buf_add(&v->print, (const char *)&len, sizeof len);
  for (i = 1; i <= n; i++) {
    const char *s = NULL;
    size_t k = 0;
    if (i > 1) lv_buf_add(&v->print, "\t", 1);
    lua_getglobal(L, "tostring");
    lua_pushvalue(L, i);
    if (lua_pcall(L, 1, 1, 0) == 0) s = lua_tolstring(L, -1, &k);
    if (v->stop) { v->print.n = from; lv_halt(L); }
    if (s == NULL || !lv_utf8(s, k)) { s = "?"; k = 1; }
    lv_buf_add(&v->print, s, k);
    lua_settop(L, n);
  }
  if (v->print.over) { v->print.n = from; v->print.over = 0; return luaL_error(L, "printed more than 4 MiB"); }
  len = v->print.n - from - sizeof len;
  memcpy(v->print.p + from, &len, sizeof len);
  lv_charge(L, (unsigned long)(len >> 4));
  return 0;
}

/* ---- protected calls: what stopped a run goes on through them ---- */

static int b_pcall (lua_State *L) {
  lv_vm *v = lv_of(L);
  int status;
  luaL_checkany(L, 1);
  lua_pushboolean(L, 1);  /* its slot must be there before the results fill the frame */
  lua_insert(L, 1);
  status = lua_pcall(L, lua_gettop(L) - 2, LUA_MULTRET, 0);
  lv_check(L, v);
  if (status != 0) { lua_pushboolean(L, 0); lua_replace(L, 1); lv_feed(L); }
  return lua_gettop(L);
}

static int b_xpcall (lua_State *L) {
  lv_vm *v = lv_of(L);
  int status;
  luaL_checkany(L, 2);
  lua_settop(L, 2);
  lua_insert(L, 1);
  lua_pushboolean(L, 1);
  lua_insert(L, 1);
  status = lua_pcall(L, 0, LUA_MULTRET, 2);
  lv_check(L, v);
  if (status != 0) { lua_pushboolean(L, 0); lua_replace(L, 1); lv_feed(L); }
  lua_remove(L, 2);
  return lua_gettop(L);
}

/* NULL when it can be resumed. */
static const char *not_resumable (lua_State *L, lua_State *co) {
  lua_Debug ar;
  if (L == co) return "running";
  switch (lua_status(co)) {
    case LUA_YIELD: return NULL;
    case 0:
      if (lua_getstack(co, 0, &ar) > 0) return "normal";
      return lua_gettop(co) == 0 ? "dead" : NULL;
    default: return "dead";
  }
}

static int resume (lua_State *L, lua_State *co, int nargs) {
  lv_vm *v = lv_of(L);
  const char *why = not_resumable(L, co);
  int status;
  if (!lua_checkstack(co, nargs)) luaL_error(L, "too many arguments to resume");
  if (why) { lua_pushfstring(L, "cannot resume %s coroutine", why); return -1; }
  lua_xmove(L, co, nargs);
  lua_setlevel(L, co);
  /* One count for both, or work split over many short coroutines would never be counted. */
  co->hookcount = L->hookcount;
  v->cur = co;
  status = lua_resume(co, nargs);
  v->cur = L;
  L->hookcount = co->hookcount;
  lv_check(L, v);
  if (status == 0 || status == LUA_YIELD) {
    int n = lua_gettop(co);
    if (!lua_checkstack(L, n + 1)) luaL_error(L, "too many results to resume");
    lua_xmove(co, L, n);
    return n;
  }
  lua_xmove(co, L, 1);
  return -1;
}

static int co_resume (lua_State *L) {
  lua_State *co = lua_tothread(L, 1);
  int n;
  luaL_argcheck(L, co, 1, "coroutine expected");
  n = resume(L, co, lua_gettop(L) - 1);
  lua_pushboolean(L, n >= 0);
  if (n < 0) n = 1;
  lua_insert(L, -(n + 1));
  return n + 1;
}

static int wrapped (lua_State *L) {
  int n = resume(L, lua_tothread(L, lua_upvalueindex(1)), lua_gettop(L));
  if (n >= 0) return n;
  if (lua_isstring(L, -1)) { luaL_where(L, 1); lua_insert(L, -2); lua_concat(L, 2); }
  return lua_error(L);
}

static int co_wrap (lua_State *L) {
  lua_State *co = lua_newthread(L);
  luaL_argcheck(L, lua_isfunction(L, 1) && !lua_iscfunction(L, 1), 1, "Lua function expected");
  lua_pushvalue(L, 1);
  lua_xmove(L, co, 1);
  lua_pushcclosure(L, wrapped, 1);
  return 1;
}

/* ---- compiling ---- */

static int b_loadstring (lua_State *L) {
  size_t n;
  const char *s = luaL_checklstring(L, 1, &n);
  const char *name = luaL_optstring(L, 2, s);
  if (n >= 3 && memcmp(s, "\xef\xbb\xbf", 3) == 0) { s += 3; n -= 3; }
  if (n && *s == '#') { const char *nl = memchr(s, '\n', n); size_t cut = nl ? (size_t)(nl - s) : n; s += cut; n -= cut; }
  if (lv_load_text(L, "", s, n, name) == 0) { lua_pushnil(L); return 2; }
  lv_check(L, lv_of(L));
  lua_pushnil(L);
  lua_insert(L, -2);
  return 2;
}

/* ---- errors ---- */

/* Message handler of every call the shim makes into an agent's functions: the seterrorhandler
   function hears the message at the raise, on top of the failing stack. */
int lv_heard (lua_State *L) {
  lv_vm *v = lv_of(L);
  if (v->stop || v->in_handler) return 1;
  lua_settop(L, 1);
  lv_slot(L, LV_ERROR_HANDLER);
  if (lua_isfunction(L, -1)) {
    if (lua_isstring(L, 1)) lua_pushvalue(L, 1); else lua_pushliteral(L, "UNKNOWN ERROR");
    v->in_handler = 1;
    lua_pcall(L, 1, 0, 0);
    v->in_handler = 0;
  }
  lua_settop(L, 1);
  /* The kept text says where it came from. A script that fails every tick is only traced until the
     list is full. */
  return v->errors < LV_ERRORS_MAX ? lv_traceback(L) : 1;
}

static int b_seterrorhandler (lua_State *L) {
  if (!lua_isfunction(L, 1)) return luaL_error(L, "Usage: seterrorhandler(errfunc)");
  lua_settop(L, 1);
  lv_set_slot(L, LV_ERROR_HANDLER);
  return 0;
}

static int b_geterrorhandler (lua_State *L) { lv_slot(L, LV_ERROR_HANDLER); return 1; }

/* Call the function below `nargs' arguments the way the engine does: an error is heard, kept for
   the host and goes no further. Leaves its results, or nothing. */
static int engine_call (lua_State *L, int nargs, int nresults) {
  lv_vm *v = lv_of(L);
  int f = lua_gettop(L) - nargs, status;
  lv_slot(L, LV_HEARD);
  lua_insert(L, f);
  status = lua_pcall(L, nargs, nresults, f);
  lv_check(L, v);
  lua_remove(L, f);
  if (status != 0) { lv_record(L, v); lv_feed(L); }
  return status;
}

static int b_runscript (lua_State *L) {
  size_t n;
  const char *s = lua_isstring(L, 1) ? lua_tolstring(L, 1, &n) : NULL;
  if (s == NULL || n == 0) return 0;
  if (lv_load_text(L, "", s, n, s) == 0) { engine_call(L, 0, 0); return 0; }
  lv_check(L, lv_of(L));
  lua_pushcfunction(L, lv_heard);
  lua_pushvalue(L, -2);
  lua_pcall(L, 1, 0, 0);
  lv_check(L, lv_of(L));
  lv_record(L, lv_of(L));
  return 0;
}

static int b_securecall (lua_State *L) {
  luaL_checkany(L, 1);
  if (lua_isstring(L, 1)) {
    lua_tostring(L, 1);
    lv_raw_global(L, 1);
    lua_replace(L, 1);
  }
  return engine_call(L, lua_gettop(L) - 1, LUA_MULTRET) == 0 ? lua_gettop(L) : 0;
}

/* Upvalues: the original and the hook. */
static int hooked (lua_State *L) {
  int n = lua_gettop(L), i, results;
  luaL_checkstack(L, 2 * n + 4, "hooksecurefunc");
  lua_pushvalue(L, lua_upvalueindex(1));
  for (i = 1; i <= n; i++) lua_pushvalue(L, i);
  lua_call(L, n, LUA_MULTRET);
  results = lua_gettop(L) - n;
  luaL_checkstack(L, n + 4, "hooksecurefunc");
  lua_pushvalue(L, lua_upvalueindex(2));
  for (i = 1; i <= n; i++) lua_pushvalue(L, i);
  engine_call(L, n, 0);
  return results;
}

static int b_hooksecurefunc (lua_State *L) {
  if (!lua_istable(L, 1)) { lv_slot(L, LV_GLOBALS); lua_insert(L, 1); }
  lua_settop(L, 3);
  if (!lua_isstring(L, 2) || !lua_isfunction(L, 3))
    return luaL_error(L, "Usage: hooksecurefunc([table,] \"function\", hookfunc)");
  lua_pushvalue(L, 2);
  lua_pushvalue(L, 2);
  lua_gettable(L, 1);
  if (!lua_isfunction(L, -1)) return luaL_error(L, "hooksecurefunc(): %s is not a function", lua_tostring(L, 2));
  lua_pushvalue(L, 3);
  lua_pushcclosure(L, hooked, 2);
  lua_settable(L, 1);
  return 0;
}

static int one (lua_State *L) { lua_pushinteger(L, 1); return 1; }
static int null (lua_State *L) { lua_pushnil(L); return 1; }
static int none (lua_State *L) { (void)L; return 0; }
static int one_nil (lua_State *L) { lua_pushinteger(L, 1); lua_pushnil(L); return 2; }

static int b_scrub (lua_State *L) {
  int i, n = lua_gettop(L);
  lv_add(L, (unsigned long)n);
  for (i = 1; i <= n; i++) {
    int t = lua_type(L, i);
    if (t != LUA_TBOOLEAN && t != LUA_TNUMBER && t != LUA_TSTRING) { lua_pushnil(L); lua_replace(L, i); }
  }
  return n;
}

/* ---- stack traces ---- */

static const char *what_name (lua_State *L, lua_Debug *ar) {
  lv_vm *v = lv_of(L);
  const char *name = NULL;
  int looked = 0;
  lua_getinfo(L, "f", ar);
  if (lua_iscfunction(L, -1)) {
    const lv_entry *e;
    lua_CFunction f = lua_tocfunction(L, -1);
    if (f == lv_native) {
      uint32_t i;
      looked = (int)v->image->nglobals;
      lua_getupvalue(L, -1, 1);
      for (i = 0; i < v->image->nglobals && !name; i++)
        if (v->image->entries[i].kind == LV_NATIVE && v->image->entries[i].id == (uint32_t)(uintptr_t)lua_touserdata(L, -1))
          name = getstr(v->image->entries[i].name);
      lua_pop(L, 1);
    }
    else if ((e = lv_entry_of_fn(v->image, f)) != NULL) name = getstr(e->name);
  }
  else if (lua_isfunction(L, -1)) {  /* a global of that value, or a field of a global table */
    const Table *g;
    const TValue *f = L->top - 1;
    int i, k;
    lv_slot(L, LV_GLOBALS);
    g = hvalue(L->top - 1);
    f = L->top - 2;
    looked = sizenode(g);
    for (i = 0; i < sizenode(g) && !name; i++) {
      const Node *n = gnode(g, i);
      if (ttisstring(key2tval(n)) && ttisfunction(gval(n)) && clvalue(gval(n)) == clvalue(f)) name = svalue(key2tval(n));
    }
    for (i = 0; i < sizenode(g) && !name; i++) {
      const Node *n = gnode(g, i);
      const Table *t;
      if (!ttisstring(key2tval(n)) || !ttistable(gval(n)) || (t = hvalue(gval(n))) == g) continue;
      if ((looked += sizenode(t)) > 20000) break;  /* an agent's tables may be of any size */
      for (k = 0; k < sizenode(t) && !name; k++) {
        const Node *m = gnode(t, k);
        if (ttisstring(key2tval(m)) && ttisfunction(gval(m)) && clvalue(gval(m)) == clvalue(f)) {
          lua_pushfstring(L, "%s.%s", svalue(key2tval(n)), svalue(key2tval(m)));
          name = lua_tostring(L, -1);
          lua_replace(L, -3);  /* keep the text where the function was */
        }
      }
    }
    lua_pop(L, 1);
  }
  lv_add(L, (unsigned long)looked >> 1);
  if (name == NULL) { lua_pop(L, 1); return NULL; }
  lua_pushstring(L, name);
  lua_replace(L, -2);
  return lua_tostring(L, -1);
}

/* How many levels lua_getstack knows, which it can only be asked one by one. */
static int depth (lua_State *L) {
  int n = 0;
  CallInfo *ci;
  for (ci = L->ci; ci > L->base_ci; ci--) { n++; if (f_isLua(ci)) n += ci->tailcalls; }
  return n;
}

/* The error as text, then "stack traceback:", as mlua's luaL_traceback for 5.1 writes it. */
int lv_traceback (lua_State *L) {
  lua_Debug ar;
  luaL_Buffer b;
  int level = 0, levels = 0, limit;
  if (lv_of(L)->stop || !lua_checkstack(L, 16)) return 1;
  if (!lua_isstring(L, 1)) {
    lua_pushcfunction(L, b_tostring);
    lua_pushvalue(L, 1);
    lua_call(L, 1, 1);
    if (!lua_isstring(L, -1)) { lua_pop(L, 1); lua_pushliteral(L, "'__tostring' must return a string"); }
    lua_replace(L, 1);
  }
  levels = depth(L);
  limit = levels > 21 ? 10 : -1;
  lua_settop(L, 1);
  luaL_buffinit(L, &b);
  { size_t n; const char *s = lua_tolstring(L, 1, &n); luaL_addlstring(&b, s, n); }
  luaL_addstring(&b, "\nstack traceback:");
  while (lua_getstack(L, level, &ar)) {
    char line[LUA_IDSIZE + 160];
    lv_add(L, 128);
    if (limit == 0) {
      int skip = levels - 1 - level - 11;
      snprintf(line, sizeof line, "\n\t...\t(skipping %d levels)", skip + 1);
      luaL_addstring(&b, line);
      level += skip;
    }
    else {
      lua_getinfo(L, "Sln", &ar);
      if (*ar.what == 't') luaL_addstring(&b, "\n\t(...tail calls...)");
      else {
        const char *name = what_name(L, &ar);
        if (ar.currentline <= 0) snprintf(line, sizeof line, "\n\t%s: in ", ar.short_src);
        else snprintf(line, sizeof line, "\n\t%s:%d: in ", ar.short_src, ar.currentline);
        /* The buffer keeps pieces on the stack, so the name has to leave it first. */
        { size_t n = strlen(line);
          if (name) snprintf(line + n, sizeof line - n, "function '%s'", name);
          else if (*ar.namewhat) snprintf(line + n, sizeof line - n, "%s '%s'", ar.namewhat, ar.name);
          else if (*ar.what == 'm') snprintf(line + n, sizeof line - n, "main chunk");
          else if (*ar.what != 'C') snprintf(line + n, sizeof line - n, "function <%s:%d>", ar.short_src, ar.linedefined);
          else snprintf(line + n, sizeof line - n, "?"); }
        if (name) lua_pop(L, 1);
        luaL_addstring(&b, line);
      }
    }
    level++;
    limit--;
  }
  luaL_pushresult(&b);
  return 1;
}

static int stack_arg (lua_State *L, int i, int otherwise) {
  double n;
  if (lua_type(L, i) != LUA_TNUMBER) return otherwise;
  n = lua_tonumber(L, i);
  if (!(n >= 0)) return n < 0 && n == floor(n) ? 0 : otherwise;
  return n > 256 ? 256 : (int)n;
}

/* debugstack([start [, count1 [, count2]]]): frames only, each ended by a newline, in Lua 5.0's
   wording. */
static int b_debugstack (lua_State *L) {
  int start = stack_arg(L, 1, 1), count1 = stack_arg(L, 2, 12), count2 = stack_arg(L, 3, 10);
  int level = start, first = 1, levels = depth(L);
  luaL_Buffer b;
  lua_settop(L, 0);
  luaL_buffinit(L, &b);
  while (level < levels) {
    lua_Debug ar;
    char line[LUA_IDSIZE + 160];
    size_t n;
    lv_add(L, 64);
    level++;
    if (level > start + count1 && first) {
      first = 0;
      if (level + count2 >= levels) level--;
      else { luaL_addstring(&b, "...\n"); level = levels - count2; }
      continue;
    }
    if (!lua_getstack(L, level - 1, &ar)) break;
    lua_getinfo(L, "Sln", &ar);
    if (ar.currentline > 0) snprintf(line, sizeof line, "%s:%d:", ar.short_src, ar.currentline);
    else snprintf(line, sizeof line, "%s:", ar.short_src);
    n = strlen(line);
    if (ar.name && *ar.name && strchr("fglm", *ar.namewhat) && *ar.namewhat && *ar.what != 't')
      snprintf(line + n, sizeof line - n, " in function `%s'\n", ar.name);
    else if (*ar.what == 'm') snprintf(line + n, sizeof line - n, " in main chunk\n");
    else if (*ar.what == 'C' || *ar.what == 't') snprintf(line + n, sizeof line - n, " ?\n");
    else snprintf(line + n, sizeof line - n, " in function <%s:%d>\n", ar.short_src, ar.linedefined);
    luaL_addstring(&b, line);
  }
  luaL_pushresult(&b);
  lv_charge(L, 0);  /* lua_getstack has counted */
  return 1;
}

/* ---- numbers ---- */

#define RAD (3.14159265358979323846 / 180.0)
static double num (lua_State *L, int i) { return luaL_checknumber(L, i); }
/* The trig globals take and return degrees, unlike math.*. */
static int d_sin (lua_State *L) { lua_pushnumber(L, sin(num(L, 1) * RAD)); return 1; }
static int d_cos (lua_State *L) { lua_pushnumber(L, cos(num(L, 1) * RAD)); return 1; }
static int d_tan (lua_State *L) { lua_pushnumber(L, tan(num(L, 1) * RAD)); return 1; }
static int d_asin (lua_State *L) { lua_pushnumber(L, asin(num(L, 1)) / RAD); return 1; }
static int d_acos (lua_State *L) { lua_pushnumber(L, acos(num(L, 1)) / RAD); return 1; }
static int d_atan (lua_State *L) { lua_pushnumber(L, atan(num(L, 1)) / RAD); return 1; }
static int d_atan2 (lua_State *L) { lua_pushnumber(L, atan2(num(L, 1), num(L, 2)) / RAD); return 1; }

/* splitmix64 over the state's own seed: rand() is one hidden state for the whole process. */
static int m_random (lua_State *L) {
  lv_vm *v = lv_of(L);
  uint64_t z = (v->rng += 0x9e3779b97f4a7c15ull);
  double r;
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
  r = (double)((z ^ (z >> 31)) >> 11) * 0x1p-53;
  switch (lua_gettop(L)) {
    case 0: lua_pushnumber(L, r); break;
    case 1: {
      int u = luaL_checkint(L, 1);
      luaL_argcheck(L, 1 <= u, 1, "interval is empty");
      lua_pushnumber(L, floor(r * u) + 1);
      break;
    }
    case 2: {
      int l = luaL_checkint(L, 1), u = luaL_checkint(L, 2);
      luaL_argcheck(L, l <= u, 2, "interval is empty");
      lua_pushnumber(L, floor(r * ((double)u - l + 1)) + l);
      break;
    }
    default: return luaL_error(L, "wrong number of arguments");
  }
  return 1;
}

static uint32_t bits (lua_State *L, int i) {
  double d = fmod(trunc(luaL_checknumber(L, i)), 4294967296.0);
  if (!(d == d)) return 0;
  return (uint32_t)(int64_t)(d < 0 ? d + 4294967296.0 : d);
}
static int signed32 (lua_State *L, uint32_t n) { lua_pushnumber(L, (double)(int32_t)n); return 1; }
static int bit_band (lua_State *L) { int i, n = lua_gettop(L); uint32_t r = n ? bits(L, 1) : 0; for (i = 2; i <= n; i++) r &= bits(L, i); return signed32(L, r); }
static int bit_bor (lua_State *L) { int i, n = lua_gettop(L); uint32_t r = 0; for (i = 1; i <= n; i++) r |= bits(L, i); return signed32(L, r); }
static int bit_bxor (lua_State *L) { int i, n = lua_gettop(L); uint32_t r = 0; for (i = 1; i <= n; i++) r ^= bits(L, i); return signed32(L, r); }
static int bit_bnot (lua_State *L) { return signed32(L, ~bits(L, 1)); }
static int bit_lshift (lua_State *L) { uint32_t a = bits(L, 1); return signed32(L, a << (bits(L, 2) & 31)); }
static int bit_rshift (lua_State *L) { uint32_t a = bits(L, 1); return signed32(L, a >> (bits(L, 2) & 31)); }
static int bit_arshift (lua_State *L) { int32_t a = (int32_t)bits(L, 1); return signed32(L, (uint32_t)(a >> (bits(L, 2) & 31))); }
static int bit_mod (lua_State *L) {
  int32_t a = (int32_t)bits(L, 1), b = (int32_t)bits(L, 2);
  luaL_argcheck(L, b != 0, 2, "zero");
  return signed32(L, b == -1 ? 0 : (uint32_t)(a % b));
}

/* ---- clocks ---- */

static int b_gettime (lua_State *L) { lua_pushnumber(L, lv_of(L)->now); return 1; }
static int b_getlocale (lua_State *L) { lua_pushliteral(L, "enUS"); return 1; }

/* For profiling only, so it reads the machine's clock and not the session's. */
static double millis (void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}
static int b_profile_start (lua_State *L) { lv_of(L)->profile_from = millis(); return 0; }
static int b_profile_stop (lua_State *L) { lua_pushnumber(L, millis() - lv_of(L)->profile_from); return 1; }

extern int lv_strtrim (lua_State *L), lv_strsplit (lua_State *L), lv_strjoin (lua_State *L),
  lv_strconcat (lua_State *L), lv_strreplace (lua_State *L), lv_strlenutf8 (lua_State *L),
  lv_format (lua_State *L), lv_time (lua_State *L), lv_date (lua_State *L), lv_difftime (lua_State *L);

/* A NULL function takes the stock name away. */
const lv_fn lv_base_fns[] = {
  {"dofile", NULL}, {"loadfile", NULL}, {"load", NULL}, {"loadstring", b_loadstring}, {"print", b_print},
  {"collectgarbage", b_collectgarbage}, {"pcall", b_pcall}, {"xpcall", b_xpcall}, {"rawget", b_rawget}, {"rawset", b_rawset}, {"next", b_next},
  {"pairs", b_pairs}, {"ipairs", b_ipairs}, {"getmetatable", b_getmetatable},
  {"setmetatable", b_setmetatable}, {"newproxy", b_newproxy}, {"tostring", b_tostring},
  {"tostringall", b_tostringall}, {"getglobal", b_getglobal}, {"setglobal", b_setglobal},
  {"strjoin", lv_strjoin}, {"strconcat", lv_strconcat}, {"strlenutf8", lv_strlenutf8},
  {"time", lv_time}, {"date", lv_date}, {"difftime", lv_difftime},
  {"sin", d_sin}, {"cos", d_cos}, {"tan", d_tan}, {"asin", d_asin}, {"acos", d_acos}, {"atan", d_atan},
  {"atan2", d_atan2},
  {"seterrorhandler", b_seterrorhandler}, {"geterrorhandler", b_geterrorhandler}, {"RunScript", b_runscript},
  {"securecall", b_securecall}, {"hooksecurefunc", b_hooksecurefunc}, {"issecure", one},
  {"issecurevariable", one_nil}, {"forceinsecure", none}, {"InCombatLockdown", null}, {"scrub", b_scrub},
  {"debugstack", b_debugstack}, {"debuglocals", none}, {"debuginfo", none}, {"debugload", none},
  {"debugprint", none}, {"debugdump", none}, {"debugbreak", none}, {"debugtimestamp", none},
  {"debugprofilestart", b_profile_start}, {"debugprofilestop", b_profile_stop},
  {"GetTime", b_gettime}, {"GetLocale", b_getlocale}, {"CreateFrame", lv_create_frame},
  {"EnumerateFrames", lv_enumerate_frames}, {"GetFramesRegisteredForEvent", lv_frames_for_event},
  {NULL, NULL}
};
const lv_fn lv_string_fns[] = {
  {"format", lv_format}, {"trim", lv_strtrim}, {"split", lv_strsplit}, {"join", lv_strjoin},
  {"replace", lv_strreplace}, {NULL, NULL}
};
const lv_fn lv_table_fns[] = { {"wipe", b_wipe}, {NULL, NULL} };
const lv_fn lv_math_fns[] = { {"random", m_random}, {"randomseed", NULL}, {NULL, NULL} };
const lv_fn lv_co_fns[] = { {"resume", co_resume}, {"wrap", co_wrap}, {NULL, NULL} };
const lv_fn lv_bit_fns[] = {
  {"band", bit_band}, {"bor", bit_bor}, {"bxor", bit_bxor}, {"bnot", bit_bnot}, {"lshift", bit_lshift},
  {"rshift", bit_rshift}, {"arshift", bit_arshift}, {"mod", bit_mod}, {NULL, NULL}
};

/* Each is the library's own function, not a second one. */
const char *const lv_aliases[][3] = {
  {"abs", "math", "abs"}, {"ceil", "math", "ceil"}, {"deg", "math", "deg"}, {"exp", "math", "exp"},
  {"floor", "math", "floor"}, {"frexp", "math", "frexp"}, {"ldexp", "math", "ldexp"}, {"log", "math", "log"},
  {"log10", "math", "log10"}, {"max", "math", "max"}, {"min", "math", "min"}, {"mod", "math", "fmod"},
  {"rad", "math", "rad"}, {"random", "math", "random"}, {"sqrt", "math", "sqrt"},
  {"format", "string", "format"}, {"gmatch", "string", "gmatch"}, {"gsub", "string", "gsub"},
  {"strbyte", "string", "byte"}, {"strchar", "string", "char"}, {"strfind", "string", "find"},
  {"strlen", "string", "len"}, {"strlower", "string", "lower"}, {"strmatch", "string", "match"},
  {"strrep", "string", "rep"}, {"strrev", "string", "reverse"}, {"strsub", "string", "sub"},
  {"strupper", "string", "upper"}, {"strtrim", "string", "trim"}, {"strsplit", "string", "split"},
  {"strreplace", "string", "replace"},
  {"foreach", "table", "foreach"}, {"foreachi", "table", "foreachi"}, {"getn", "table", "getn"},
  {"sort", "table", "sort"}, {"tinsert", "table", "insert"}, {"tremove", "table", "remove"},
  {"wipe", "table", "wipe"},
  {NULL, NULL, NULL}
};
