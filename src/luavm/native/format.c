/* string.format for a native: SetFormattedText and the like put their format and its arguments on
   the stack, and get the text back. Lua's error, if there is one, never leaves this file. */
#include "luavm.h"

int lv_format (lua_State *L);

/* The values from `from' on become one: the text, or what is wrong with them. */
int32_t lv_ui_format (uint64_t h, int32_t from) {
  lua_State *L = ((lv_vm *)(uintptr_t)h)->cur;
  int n = lua_gettop(L) - from + 1;
  if (n < 0) { lua_settop(L, from - 1); n = 0; }
  lua_checkstack(L, 8);
  lua_pushcfunction(L, lv_format);
  lua_insert(L, from);
  return lua_pcall(L, n, 1, 0) == 0;
}
