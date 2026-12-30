/* For the loader of the interface: calling one of Blood's own natives from another, and telling two
   tables apart. */
#include "luavm.h"

#define VM(h) ((lv_vm *)(uintptr_t)(h))

/* From here on place 1 of the stack is a nil on top of what there was, and what is pushed next is at
   2, 3, ..: so a native finds its arguments as if Lua had called it as a method. Returns what
   lv_calls_end needs to put it back. A state without room for it gives the native fewer arguments. */
uint64_t lv_calls_begin (uint64_t h) {
  lua_State *L = VM(h)->cur;
  uint64_t was = (uint64_t)(L->base - L->stack);
  if (!lua_checkstack(L, 24)) VM(h)->overflow = VM(h)->running;
  L->base = L->top;
  lua_pushnil(L);
  return was;
}

/* What was pushed since goes, and the places are as they were. */
void lv_calls_end (uint64_t h, uint64_t was) {
  lua_State *L = VM(h)->cur;
  L->top = L->base;
  L->base = L->stack + was;
}

/* The address of the table at i, 0 when there is none: the same number is the same table. */
uint64_t lv_calls_table (uint64_t h, int32_t i) {
  lua_State *L = VM(h)->cur;
  return lua_istable(L, i) ? (uint64_t)(uintptr_t)lua_topointer(L, i) : 0;
}

/* Push _G[name], also when it is a function of the image that nobody has asked for yet. nil for nothing,
   and for a widget that _G has still to learn of. */
void lv_calls_global (uint64_t h, const uint8_t *s, size_t n) {
  lv_vm *v = VM(h);
  lua_State *L = v->cur;
  int i;
  if (!lua_checkstack(L, 12)) { v->overflow = v->running; return; }
  lua_pushlstring(L, n ? (const char *)s : "", n);
  i = lv_find_global(v->image, rawtsvalue(L->top - 1));
  lv_slot(L, LV_GLOBALS);
  lua_insert(L, -2);
  lua_rawget(L, -2);
  lua_remove(L, -2);
  if (lua_isnil(L, -1) && i >= 0 && i < (int)v->image->nglobals && !((v->given[i / 32] >> (i % 32)) & 1)) {
    lua_pop(L, 1);
    if (!lv_give(L, v, i)) lua_pushnil(L);
  }
}
