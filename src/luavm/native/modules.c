/* `require' for the agent's own modules and the built-in library: the one door in the sandbox.
   From crates/wrathplus-agent/src/env.rs. Reading files is the host's: it answers
   LV_MODULE_SOURCE with a module's text, or with nil and why not, and LV_MODULE_LIST with the
   names it has. */
#include <stdio.h>
#include <string.h>

#include "luavm.h"

/* Dot-separated words of letters, digits and underscores. */
static int valid (const char *s, size_t n) {
  size_t i, word = 0;
  if (n == 0 || n > 128) return 0;
  for (i = 0; i < n; i++) {
    char c = s[i];
    if (c == '.') { if (word == 0) return 0; word = 0; }
    else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_') word++;
    else return 0;
  }
  return word > 0;
}

/* The module name at stack index 1, which must be valid. */
static const char *module_name (lua_State *L, const char *who) {
  size_t n;
  const char *s = luaL_checklstring(L, 1, &n);
  luaL_Buffer b;
  size_t i;
  if (valid(s, n)) return s;
  luaL_buffinit(L, &b);
  luaL_addstring(&b, who);
  luaL_addstring(&b, ": bad module name \"");
  for (i = 0; i < n && i < 256; i++) {
    unsigned char c = (unsigned char)s[i];
    char esc[12];
    if (c == '"' || c == '\\') { luaL_addchar(&b, '\\'); luaL_addchar(&b, (char)c); }
    else if (c == '\n') luaL_addstring(&b, "\\n");
    else if (c == '\r') luaL_addstring(&b, "\\r");
    else if (c == '\t') luaL_addstring(&b, "\\t");
    else if (c == '\0') luaL_addstring(&b, "\\0");
    else if (c < 0x20 || c == 0x7f) { snprintf(esc, sizeof esc, "\\u{%x}", c); luaL_addstring(&b, esc); }
    else luaL_addchar(&b, (char)c);
  }
  luaL_addchar(&b, '"');
  luaL_pushresult(&b);
  luaL_error(L, "%s", lua_tostring(L, -1));
  return NULL;
}

static void loaded (lua_State *L) {
  lua_getfield(L, LUA_GLOBALSINDEX, "__wp_loaded");
  if (!lua_istable(L, -1)) luaL_error(L, "__wp_loaded is not a table");
}

static void ask_host (lua_State *L, uint32_t id, int nargs, int nresults) {
  lua_pushlightuserdata(L, (void *)(uintptr_t)id);
  lua_pushcclosure(L, lv_native, 1);
  lua_insert(L, -nargs - 1);
  lua_call(L, nargs, nresults);
}

/* Raise why a module can't be read, and remember it: the reply calls it a syntax error and not one of running. */
static void unreadable (lua_State *L) {
  lua_pushvalue(L, -1);
  lv_set_slot(L, LV_SYNTAX);
  lua_error(L);
}

/* Push the module's chunk, not yet run. */
static void chunk (lua_State *L, const char *name) {
  const lv_image *g = lv_of(L)->image;
  const char *text;
  size_t n;
  uint32_t i;
  for (i = 0; i < g->nchunks; i++) {
    const lv_chunk *c = &g->chunks[i];
    if (strcmp(getstr(c->name), name) != 0) continue;
    if (c->code) { lv_push_code(L, c->code); return; }
    lua_pushfstring(L, "@agent/%s.lua", name);
    if (lv_load_text(L, "", getstr(c->source), c->source->tsv.len, lua_tostring(L, -1)) != 0) unreadable(L);
    return;
  }
  lua_pushstring(L, name);
  ask_host(L, LV_MODULE_SOURCE, 1, 2);
  if (!lua_isstring(L, -2))
    luaL_error(L, "require: module %s not found (%s)", name, lua_isstring(L, -1) ? lua_tostring(L, -1) : "no such module");
  text = lua_tolstring(L, -2, &n);
  lua_pushfstring(L, "@agent/%s.lua", name);
  if (lv_load_text(L, "", text, n, lua_tostring(L, -1)) != 0) unreadable(L);
}

/* Push the module of that name, running it if it isn't there. */
static void load_module (lua_State *L, const char *name) {
  int base;
  luaL_checkstack(L, 12, "require");
  loaded(L);
  base = lua_gettop(L);
  lua_getfield(L, base, name);
  if (lua_isnil(L, -1)) {
    chunk(L, name);
    lua_pushstring(L, name);
    lua_call(L, 1, 1);
    if (lua_isnil(L, -1)) { lua_pop(L, 1); lua_pushboolean(L, 1); }
    lua_pushvalue(L, -1);
    lua_setfield(L, base, name);
  }
  lua_replace(L, base);
  lua_settop(L, base);
}

/* Call a loaded module's stop() and forget the module. Pushes whether it was loaded and what stop
   raised, or nil: a module that can't stop can still be replaced. */
static void stop_module (lua_State *L, const char *name) {
  int base;
  luaL_checkstack(L, 12, "unload");
  loaded(L);
  base = lua_gettop(L);
  lua_getfield(L, base, name);
  if (lua_isnil(L, -1)) { lua_settop(L, base - 1); lua_pushboolean(L, 0); lua_pushnil(L); return; }
  lua_pushnil(L);                    /* base + 2: the error */
  if (lua_istable(L, base + 1)) {
    lua_getfield(L, base + 1, "stop");
    if (lua_isfunction(L, -1)) {
      int status;
      lv_slot(L, LV_TRACEBACK);
      lua_insert(L, -2);
      status = lua_pcall(L, 0, 0, base + 3);
      lv_check(L, lv_of(L));
      if (status != 0) {
        lua_pushliteral(L, "runtime error: ");
        lua_insert(L, -2);
        if (!lua_isstring(L, -1)) { lua_pop(L, 1); lua_pushliteral(L, "nil"); }
        lua_concat(L, 2);
        lua_replace(L, base + 2);
      }
    }
  }
  lua_pushnil(L);
  lua_setfield(L, base, name);
  lua_settop(L, base + 2);
  lua_pushboolean(L, 1);
  lua_replace(L, base);
  lua_remove(L, base + 1);
}

static int m_require (lua_State *L) {
  const char *name = module_name(L, "require");
  lua_settop(L, 1);
  load_module(L, name);
  return 1;
}

static int try_load (lua_State *L) { load_module(L, lua_tostring(L, 1)); return 1; }

static int m_reload (lua_State *L) {
  const char *name = module_name(L, "unload");
  int status;
  lua_settop(L, 1);
  stop_module(L, name);              /* 2: was it loaded, 3: the error */
  lua_pushcfunction(L, try_load);
  lua_pushvalue(L, 1);
  status = lua_pcall(L, 1, 1, 0);
  lv_check(L, lv_of(L));
  if (status == 0) { lua_pushvalue(L, 3); return 2; }
  if (lua_isstring(L, 3) && lua_isstring(L, -1))
    lua_pushfstring(L, "%s (previous instance's stop() also failed: %s)", lua_tostring(L, -1), lua_tostring(L, 3));
  return lua_error(L);
}

static int m_unload (lua_State *L) {
  const char *name = module_name(L, "unload");
  lua_settop(L, 1);
  stop_module(L, name);
  return 2;
}

static int m_list (lua_State *L) {
  lua_settop(L, 0);
  ask_host(L, LV_MODULE_LIST, 0, 1);
  if (!lua_istable(L, -1)) lua_newtable(L);
  return 1;
}

/* Turn the module functions on, then load the built-in modules in order, each under its global. */
void lv_modules (lua_State *L, lv_vm *v) {
  const lv_image *g = v->image;
  uint32_t i;
  v->modules = 1;
  lua_newtable(L);
  lua_setglobal(L, "__wp_loaded");
  for (i = 0; i < g->nchunks; i++) {
    if (g->chunks[i].global == NULL) continue;
    load_module(L, getstr(g->chunks[i].name));
    lua_setglobal(L, getstr(g->chunks[i].global));
  }
}

const lv_fn lv_env_fns[] = {
  {"require", m_require}, {"AgentReload", m_reload}, {"AgentUnload", m_unload}, {"AgentModules", m_list},
  {NULL, NULL}
};
