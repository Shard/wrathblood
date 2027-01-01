/* Frames, as far as code without a screen needs them: CreateFrame, scripts, events, OnUpdate,
   shown and hidden, and the text of a tooltip.
   From crates/wrathplus-ui/src/script/{event,tick,script_kinds,raise}.rs and
   object/{create_args,events_regions}.rs.
   Left out: templates (a template's name is accepted and ignored), layout, textures and input.
   Their methods exist and do nothing, so a script that also draws still runs. */
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "luavm.h"
#include "lstring.h"

#define MAX_FRAMES 65536
#define MAX_NEST 64       /* frames inside each other: a walk down keeps its way in an array */

enum { K_BUTTON = 1, K_EDIT, K_TIP, K_MOVIE, K_MODEL, K_VALUE, K_SCROLL, K_COLOR, K_LINK, K_CHAT, K_REGION };

static const struct { const char *name; uint8_t own; } KINDS[] = {
  {"Frame", 0}, {"Button", K_BUTTON}, {"CheckButton", K_BUTTON}, {"LootButton", K_BUTTON}, {"EditBox", K_EDIT},
  {"GameTooltip", K_TIP}, {"MovieFrame", K_MOVIE}, {"Model", K_MODEL}, {"PlayerModel", K_MODEL},
  {"DressUpModel", K_MODEL}, {"TabardModel", K_MODEL}, {"StatusBar", K_VALUE}, {"Slider", K_VALUE},
  {"ScrollFrame", K_SCROLL}, {"ColorSelect", K_COLOR}, {"SimpleHTML", K_LINK}, {"MessageFrame", K_LINK},
  {"ScrollingMessageFrame", K_CHAT}, {"WorldFrame", 0}, {"Minimap", 0}, {"Cooldown", 0}, {"QuestPOIFrame", 0},
  {"Texture", K_REGION}, {"FontString", K_REGION}
};
#define NKINDS ((int)(sizeof KINDS / sizeof KINDS[0]))
#define TEXTURE (NKINDS - 2)
#define FONT_STRING (NKINDS - 1)

/* Each frame type's own scripts, then everybody's. Names are matched without regard to case. */
static const char *const SCRIPTS[] = {
  "OnEvent\0OnLoad\0OnSizeChanged\0OnUpdate\0OnShow\0OnHide\0OnEnter\0OnLeave\0OnMouseDown\0OnMouseUp\0"
  "OnMouseWheel\0OnDragStart\0OnDragStop\0OnReceiveDrag\0OnChar\0OnKeyDown\0OnKeyUp\0OnAttributeChanged\0"
  "OnEnable\0OnDisable\0",
  "PreClick\0OnClick\0PostClick\0OnDoubleClick\0",
  "OnEnterPressed\0OnEscapePressed\0OnSpacePressed\0OnTabPressed\0OnTextChanged\0OnTextSet\0OnCursorChanged\0"
  "OnInputLanguageChanged\0OnEditFocusGained\0OnEditFocusLost\0OnCharComposition\0",
  "OnTooltipSetDefaultAnchor\0OnTooltipCleared\0OnTooltipAddMoney\0OnTooltipSetUnit\0OnTooltipSetItem\0"
  "OnTooltipSetSpell\0OnTooltipSetQuest\0OnTooltipSetAchievement\0OnTooltipSetEquipmentSet\0OnTooltipSetFrameStack\0",
  "OnMovieFinished\0OnMovieShowSubtitle\0OnMovieHideSubtitle\0",
  "OnUpdateModel\0OnAnimFinished\0",
  "OnValueChanged\0OnMinMaxChanged\0",
  "OnHorizontalScroll\0OnVerticalScroll\0OnScrollRangeChanged\0",
  "OnColorSelect\0",
  "OnHyperlinkEnter\0OnHyperlinkLeave\0OnHyperlinkClick\0",
  "OnMessageScrollChanged\0OnHyperlinkEnter\0OnHyperlinkLeave\0OnHyperlinkClick\0",
  ""
};

/* Methods of things that only a screen would show. */
static const char SILENT[] =
  "AddFontStrings\0AddTexture\0AllowAttributeChanges\0ClearAllPoints\0DisableDrawLayer\0EnableDrawLayer\0"
  "EnableJoystick\0EnableKeyboard\0EnableMouse\0EnableMouseWheel\0FadeOut\0IgnoreDepth\0Lower\0Raise\0"
  "RegisterForClicks\0RegisterForDrag\0SetAllPoints\0SetAlpha\0SetAnchorType\0SetBackdrop\0SetBackdropBorderColor\0"
  "SetBackdropColor\0SetBlendMode\0SetClampRectInsets\0SetClampedToScreen\0SetDontSavePosition\0SetDrawLayer\0"
  "SetFont\0SetFontObject\0SetFrameLevel\0SetFrameStrata\0SetHeight\0SetHitRectInsets\0SetJustifyH\0SetJustifyV\0"
  "SetMaxResize\0SetMinResize\0SetMinimumWidth\0SetMovable\0SetPadding\0SetPoint\0SetResizable\0SetScale\0"
  "SetShadowColor\0SetShadowOffset\0SetSize\0SetTexCoord\0SetTextColor\0SetTexture\0SetToplevel\0SetUserPlaced\0"
  "SetVertexColor\0SetWidth\0SetNormalTexture\0SetPushedTexture\0SetHighlightTexture\0SetDisabledTexture\0"
  "StartMoving\0StartSizing\0StopAnimating\0StopMovingOrSizing\0";
static const char ZERO[] =
  "GetWidth\0GetHeight\0GetFrameLevel\0GetNumPoints\0GetNumRegions\0GetLeft\0GetRight\0GetTop\0GetBottom\0GetStringWidth\0";
static const char ONE[] = "GetAlpha\0GetEffectiveAlpha\0GetScale\0GetEffectiveScale\0";

static int in_list (const char *list, const char *name) {
  for (; *list; list += strlen(list) + 1) if (strcmp(list, name) == 0) return 1;
  return 0;
}

static const char *script_kind (int own, const char *name) {
  int k;
  for (k = 0; k < 2; k++) {
    const char *s = SCRIPTS[k == 0 ? own : 0];
    for (; *s; s += strlen(s) + 1) if (strcasecmp(s, name) == 0) return s;
  }
  return NULL;
}

/* ---- the frame behind a value ---- */

static uint32_t frame_at (lua_State *L, int i) {
  uint32_t id = 0;
  if (lua_istable(L, i)) {
    lua_rawgeti(L, i, 0);
    if (lua_type(L, -1) == LUA_TLIGHTUSERDATA) {
      uintptr_t p = (uintptr_t)lua_touserdata(L, -1);
      if (p >= 1 && p <= lv_of(L)->nframes) id = (uint32_t)p;
    }
    lua_pop(L, 1);
  }
  return id;
}

static uint32_t self (lua_State *L) {
  uint32_t id = frame_at(L, 1);
  if (id == 0) luaL_error(L, "Attempt to find 'this' in non-framescript object");
  return id;
}

#define FRAME(L, id) (&lv_of(L)->frames[(id) - 1])

static void push_frame (lua_State *L, uint32_t id) {
  if (id == 0) { lua_pushnil(L); return; }
  lv_slot(L, LV_FRAMES);
  lua_rawgeti(L, -1, (int)id);
  lua_remove(L, -2);
}

/* A table in a registry slot, made on first use. */
static void shelf (lua_State *L, int slot) {
  lv_slot(L, slot);
  if (lua_istable(L, -1)) return;
  lua_pop(L, 1);
  lua_newtable(L);
  lua_pushvalue(L, -1);
  lv_set_slot(L, slot);
}

/* The table of a frame's scripts, and its name and text under keys no script has; nil when there is
   none and `make' is 0. */
static void private (lua_State *L, uint32_t id, int make) {
  shelf(L, LV_PRIVATE);
  lua_rawgeti(L, -1, (int)id);
  if (make && !lua_istable(L, -1)) {
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushvalue(L, -1);
    lua_rawseti(L, -3, (int)id);
  }
  lua_remove(L, -2);
}

static void get_private (lua_State *L, uint32_t id, const char *key) {
  private(L, id, 0);
  if (!lua_istable(L, -1)) return;  /* that nil is the answer */
  lua_pushstring(L, key);
  lua_rawget(L, -2);
  lua_remove(L, -2);
}

/* Pops the value. */
static void set_private (lua_State *L, uint32_t id, const char *key) {
  private(L, id, 1);
  lua_pushstring(L, key);
  lua_pushvalue(L, -3);
  lua_rawset(L, -3);
  lua_pop(L, 2);
}

/* ---- calling a script ---- */

static void get_global (lua_State *L, const char *name) {
  lv_slot(L, LV_GLOBALS);
  lua_pushstring(L, name);
  lua_rawget(L, -2);
  lua_remove(L, -2);
}

/* _G[name] = the value at stack index i. */
static void set_global (lua_State *L, const char *name, int i) {
  lua_pushvalue(L, i);
  lv_slot(L, LV_GLOBALS);
  lua_pushstring(L, name);
  lua_pushvalue(L, -3);
  lua_rawset(L, -3);
  lua_pop(L, 2);
}

static const char *arg_name (char *to, int i) { snprintf(to, 16, "arg%d", i); return to; }

/* Run a frame's `script' with the `nargs' values from stack index `first'. For OnEvent the first of
   them is the event. They are its arguments, and the globals this, event and arg1.. that older
   scripts read, which are put back after it. */
static void fire (lua_State *L, uint32_t id, const char *script, int first, int nargs) {
  lv_vm *v = lv_of(L);
  int base = lua_gettop(L), event = strcmp(script, "OnEvent") == 0, n = nargs - event, i, saved, status, alone;
  char name[16];
  luaL_checkstack(L, 2 * nargs + 16, "handler");
  get_private(L, id, script);
  if (!lua_isfunction(L, -1)) { lua_settop(L, base); return; }
  saved = lua_gettop(L) + 1;
  get_global(L, "this");
  if (event) get_global(L, "event");
  for (i = 1; i <= n; i++) get_global(L, arg_name(name, i));
  push_frame(L, id);
  set_global(L, "this", lua_gettop(L));
  if (event) set_global(L, "event", first);
  for (i = 1; i <= n; i++) set_global(L, arg_name(name, i), first + event + i - 1);

  lv_slot(L, LV_HEARD);
  lua_insert(L, -2);
  lua_pushvalue(L, base + 1);
  lua_insert(L, -2);
  for (i = 0; i < nargs; i++) lua_pushvalue(L, first + i);
  alone = v->each_handler && v->depth == 0;
  if (alone) lv_settle(v);
  v->depth++;
  status = lua_pcall(L, nargs + 1, 0, -nargs - 3);
  v->depth--;

  set_global(L, "this", saved);
  if (event) set_global(L, "event", saved + 1);
  for (i = 1; i <= n; i++) set_global(L, arg_name(name, i), saved + event + i);
  if (status != 0) {
    lv_record(L, v);
    if (v->stop == LV_BUDGET && alone) v->ran_out = 1;
  }
  /* A handler of a tick or an event has a budget of its own. The next one runs all the same, and
     finding it isn't paid for from what this one has left. */
  if (alone) lv_settle(v);
  lv_check(L, v);
  lua_settop(L, base);
  if (status != 0) lv_feed(L);
}

/* Whether what all handlers of this event or tick may use together is not gone yet. */
static int spare (lv_vm *v) {
  if (!v->each_handler || v->depth || v->total / LV_WHOLE < v->limit) return 1;
  v->ran_out = 1;
  return 0;
}

/* Whether a frame comes into view or goes out of it now, noted at once. */
static int turns (lua_State *L, uint32_t id, int show) {
  lv_frame *f = FRAME(L, id);
  if (show ? (f->visible || !f->shown || (f->parent && !FRAME(L, f->parent)->visible)) : !f->visible) return 0;
  f->visible = (uint8_t)show;
  lv_charge(L, lv_of(L)->nframes >> 2);
  return 1;
}

/* A frame is told after its children, both ways. The way down is kept here and not on the C stack:
   a handler may move the frames around while the walk is among them, and so make it longer. */
static void walk (lua_State *L, uint32_t id, int show) {
  uint32_t way[MAX_NEST], i = 0, n = lv_of(L)->nframes;
  int at = 0;
  if (!turns(L, id, show)) return;
  way[0] = id;
  while (at >= 0) {
    if (++i > n) {
      i = way[at--];
      fire(L, i, show ? "OnShow" : "OnHide", 1, 0);
    }
    else if (FRAME(L, i)->parent == way[at] && KINDS[FRAME(L, i)->kind].own != K_REGION && turns(L, i, show)) {
      if (++at == MAX_NEST) luaL_error(L, "more than %d frames inside each other", MAX_NEST);
      way[at] = i;
      i = 0;
    }
  }
}

/* How many levels of others are inside a frame. */
static int height (lua_State *L, uint32_t id) {
  uint32_t i, up, n = lv_of(L)->nframes;
  unsigned long steps = n;
  int most = 0, k;
  for (i = 1; i <= n; i++) {
    for (k = 0, up = i; up && up != id; up = FRAME(L, up)->parent) k++;
    steps += (unsigned long)k;
    if (up == id && k > most) most = k;
  }
  lv_charge(L, steps >> 1);
  return most;
}

static void set_shown (lua_State *L, uint32_t id, int show) {
  FRAME(L, id)->shown = (uint8_t)show;
  walk(L, id, show);
}

/* ---- events ---- */

/* The array of the frames that hear `name', in the order they asked; the key is on top and goes. */
static int listeners (lua_State *L, int make) {
  shelf(L, LV_EVENTS);
  lua_pushvalue(L, -2);
  lua_rawget(L, -2);
  if (make && !lua_istable(L, -1)) {
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushvalue(L, -3);
    lua_pushvalue(L, -2);
    lua_rawset(L, -4);
  }
  lua_replace(L, -3);
  lua_pop(L, 1);
  if (lua_istable(L, -1)) return 1;
  lua_pop(L, 1);
  return 0;
}

static uint32_t listener (lua_State *L, int list, int pos) {
  uint32_t id;
  lua_rawgeti(L, list, pos);
  id = (uint32_t)lua_tointeger(L, -1);
  lua_pop(L, 1);
  return id;
}

/* Its place in the list, or 0. */
static int find (lua_State *L, int list, uint32_t id) {
  int i;
  uint32_t x;
  for (i = 1; (x = listener(L, list, i)) != 0; i++) if (x == id) break;
  lv_charge(L, (unsigned long)i);
  return x ? i : 0;
}

static void hear (lua_State *L, uint32_t id) {
  listeners(L, 1);
  if (!find(L, lua_gettop(L), id)) {
    lua_pushinteger(L, (lua_Integer)id);
    lua_rawseti(L, -2, (int)lua_objlen(L, -2) + 1);
  }
  lua_pop(L, 1);
}

static void unhear (lua_State *L, uint32_t id) {
  int i, list;
  if (!listeners(L, 0)) return;
  list = lua_gettop(L);
  if ((i = find(L, list, id)) != 0)
    do { lua_rawgeti(L, list, i + 1); lua_rawseti(L, list, i); } while (listener(L, list, i++) != 0);
  lua_pop(L, 1);
}

/* Call each listener of the key on top. The next one is remembered before a handler runs, and the
   walk ends if that one has gone, as the client's list walk does. */
static void tell (lua_State *L, int nargs, int not_in) {
  int list, pos;
  uint32_t at, next;
  if (!listeners(L, 0)) return;
  list = lua_gettop(L);
  /* It is mostly where it was. */
  for (at = listener(L, list, 1), pos = 1; at && (listener(L, list, pos) == at || (pos = find(L, list, at)) != 0); at = next, pos++) {
    if (!spare(lv_of(L))) break;
    next = listener(L, list, pos + 1);
    if (!not_in || !find(L, not_in, at)) fire(L, at, "OnEvent", 1, nargs);
  }
  lua_pop(L, 1);
}

/* (event, ...): its listeners, then the frames that hear everything. */
int lv_fire_event (lua_State *L) {
  int nargs = lua_gettop(L), named;
  if (lv_of(L)->ui) return lv_ui_event(L);
  luaL_checkstack(L, 8, "event");
  lua_pushvalue(L, 1);
  tell(L, nargs, 0);
  lua_pushvalue(L, 1);
  named = listeners(L, 0) ? lua_gettop(L) : 0;
  lua_pushinteger(L, 0);
  tell(L, nargs, named);
  return 0;
}

/* Whether a frame hears the event. An interface keeps its own lists, and the answer is yes for it. */
uint32_t lv_hears (uint64_t h, const uint8_t *s, size_t n) {
  lv_vm *v = (lv_vm *)(uintptr_t)h;
  lua_State *L = v->cur;
  int top = lua_gettop(L), k, yes = 0;
  if (v->ui) return 1;
  if (!lua_checkstack(L, 8)) return 0;
  for (k = 0; k < 2 && !yes; k++) {
    if (k) lua_pushinteger(L, 0); else lua_pushlstring(L, (const char *)s, n);
    yes = listeners(L, 0) && listener(L, lua_gettop(L), 1) != 0;
    lua_settop(L, top);
  }
  return (uint32_t)yes;
}

/* What natives have raised, in order. */
void lv_drain (lua_State *L, lv_vm *v) {
  uint32_t i, n = v->raised;
  int top = lua_gettop(L);
  luaL_checkstack(L, 8, "events");
  v->raised = 0;
  lv_slot(L, LV_RAISED);
  lua_pushnil(L);
  lv_set_slot(L, LV_RAISED);
  for (i = 1; i <= n; i++) {
    int k, count;
    lua_rawgeti(L, top + 1, (int)i);
    lua_getfield(L, -1, "n");
    count = (int)lua_tointeger(L, -1);
    lua_pop(L, 1);
    luaL_checkstack(L, count + 4, "event");
    lua_pushcfunction(L, lv_fire_event);
    for (k = 1; k <= count + 1; k++) lua_rawgeti(L, top + 2, k);
    lua_call(L, count + 1, 0);
    lua_settop(L, top + 1);
  }
  lua_settop(L, top);
}

/* (elapsed): OnUpdate of every visible frame that has one, in the order they were made. Which
   frames is settled before the first runs. When the last tick had to leave some out, this one starts
   with them. */
int lv_tick_frames (lua_State *L) {
  lv_vm *v = lv_of(L);
  uint32_t i, k, n = v->nframes, first = v->late;
  v->late = 0;
  if (v->raised) lv_drain(L, v);
  if (v->ui) return lv_ui_tick(L);
  for (i = 1; i <= n; i++) { lv_frame *f = FRAME(L, i); f->due = f->visible && f->on_update; }
  for (k = 0; k < n; k++) {
    i = (first + k) % n + 1;
    if (!FRAME(L, i)->due) continue;
    if (!spare(v)) { v->late = i - 1; break; }
    FRAME(L, i)->due = 0;
    fire(L, i, "OnUpdate", 1, 1);
  }
  return 0;
}

/* ---- making one ---- */

static int method (lua_State *L);

static void set_kind (lua_State *L, int kind) {
  shelf(L, LV_KIND_METAS);
  lua_rawgeti(L, -1, kind + 1);
  if (!lua_istable(L, -1)) {
    lua_pop(L, 1);
    lua_createtable(L, 0, 1);
    lua_newtable(L);                 /* the methods, each looked up once */
    lua_createtable(L, 0, 1);
    lua_pushinteger(L, kind);
    lua_pushcclosure(L, method, 1);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    lua_setfield(L, -2, "__index");
    lua_pushvalue(L, -1);
    lua_rawseti(L, -3, kind + 1);
  }
  lua_remove(L, -2);
  lua_setmetatable(L, -2);
}

/* Pushes the new object. `name' is a stack index or 0. */
static uint32_t make (lua_State *L, int kind, uint32_t parent, int name) {
  lv_vm *v = lv_of(L);
  lv_frame *f;
  uint32_t id, up;
  int depth = 0;
  luaL_checkstack(L, 8, "frame");
  for (up = parent; up; up = FRAME(L, up)->parent) depth++;
  if (depth >= MAX_NEST) luaL_error(L, "CreateFrame: more than %d frames inside each other", MAX_NEST);
  if (v->nframes >= MAX_FRAMES) luaL_error(L, "CreateFrame: more than %d frames", MAX_FRAMES);
  if (v->nframes == v->cap_frames) {
    uint32_t cap = v->cap_frames ? v->cap_frames * 2 : 8;
    luaM_reallocvector(L, v->frames, v->cap_frames, cap, lv_frame);
    v->cap_frames = cap;
  }
  lua_createtable(L, 1, 1);
  id = v->nframes + 1;
  lua_pushlightuserdata(L, (void *)(uintptr_t)id);
  lua_rawseti(L, -2, 0);
  set_kind(L, kind);
  shelf(L, LV_FRAMES);
  lua_pushvalue(L, -2);
  lua_rawseti(L, -2, (int)id);
  lua_pop(L, 1);
  f = &v->frames[id - 1];
  memset(f, 0, sizeof *f);
  v->nframes = id;
  f->kind = (uint8_t)kind;
  f->parent = parent;
  f->shown = 1;
  f->visible = !parent || FRAME(L, parent)->visible;
  if (name) {
    lua_pushvalue(L, name);
    set_private(L, id, "name");
    /* A name that is taken keeps what it has. */
    lv_raw_global(L, name);
    if (lua_isnil(L, -1)) set_global(L, lua_tostring(L, name), lua_gettop(L) - 1);
    lua_pop(L, 1);
  }
  return id;
}

/* CreateFrame(type [, name] [, parent] [, template] [, id]) */
int lv_create_frame (lua_State *L) {
  const char *type;
  uint32_t parent = 0, id;
  int kind;
  lua_settop(L, 5);
  if (!lua_isstring(L, 1) || !(lua_isnil(L, 3) || lua_istable(L, 3)))
    return luaL_error(L, "Usage: CreateFrame(\"frameType\" [, \"name\"] [, parent] [, \"template\"] [, id])");
  type = lua_tostring(L, 1);
  if (lua_isstring(L, 2)) lua_tostring(L, 2);
  if (lua_istable(L, 3)) {
    parent = frame_at(L, 3);
    if (parent == 0) return luaL_error(L, "CreateFrame: Couldn't find 'this' in parent object");
    if (KINDS[FRAME(L, parent)->kind].own == K_REGION)
      return luaL_error(L, "CreateFrame: Wrong parent object type, expected frame");
  }
  for (kind = 0; kind < TEXTURE && strcasecmp(KINDS[kind].name, type) != 0; kind++) ;
  if (kind == TEXTURE) return luaL_error(L, "CreateFrame: Unknown frame type '%s'", type);
  id = make(L, kind, parent, lua_isstring(L, 2) ? 2 : 0);
  if (lua_isstring(L, 5)) FRAME(L, id)->wow_id = (int64_t)lua_tonumber(L, 5);
  return 1;
}

/* EnumerateFrames([frame]): the one made after it, or the first. */
int lv_enumerate_frames (lua_State *L) {
  uint32_t id = lua_isnoneornil(L, 1) ? 0 : frame_at(L, 1);
  while (++id <= lv_of(L)->nframes) if (KINDS[FRAME(L, id)->kind].own != K_REGION) { push_frame(L, id); return 1; }
  lua_pushnil(L);
  return 1;
}

/* GetFramesRegisteredForEvent(event) */
int lv_frames_for_event (lua_State *L) {
  int i, list;
  uint32_t id;
  luaL_checkstring(L, 1);
  lua_settop(L, 1);
  if (!listeners(L, 0)) return 0;
  list = lua_gettop(L);
  for (i = 1; (id = listener(L, list, i)) != 0; i++) { luaL_checkstack(L, 4, "frames"); push_frame(L, id); }
  lv_charge(L, (unsigned long)i << 3);
  return i - 1;
}

/* ---- methods ---- */

static int flag (lua_State *L, int on) { if (on) lua_pushinteger(L, 1); else lua_pushnil(L); return 1; }

static const char *owner_name (lua_State *L, uint32_t id) {
  get_private(L, id, "name");
  return lua_isstring(L, -1) ? lua_tostring(L, -1) : "<unnamed>";
}

static const char *need_script (lua_State *L, uint32_t id) {
  const char *name = luaL_checkstring(L, 2), *kind = script_kind(KINDS[FRAME(L, id)->kind].own, name);
  if (kind == NULL) luaL_error(L, "%s doesn't have a \"%s\" script", owner_name(L, id), name);
  return kind;
}

static void put_script (lua_State *L, uint32_t id, const char *kind) {
  if (strcmp(kind, "OnUpdate") == 0) FRAME(L, id)->on_update = !lua_isnil(L, -1);
  set_private(L, id, kind);
}

static int f_SetScript (lua_State *L) {
  uint32_t id = self(L);
  const char *kind = need_script(L, id);
  lua_settop(L, 3);
  if (!lua_isnil(L, 3)) luaL_checktype(L, 3, LUA_TFUNCTION);
  put_script(L, id, kind);
  return 0;
}

static int f_GetScript (lua_State *L) {
  uint32_t id = self(L);
  get_private(L, id, need_script(L, id));
  return 1;
}

static int f_HasScript (lua_State *L) {
  uint32_t id = self(L);
  return flag(L, script_kind(KINDS[FRAME(L, id)->kind].own, luaL_checkstring(L, 2)) != NULL);
}

static int hooked_script (lua_State *L) {
  int i, k, n = lua_gettop(L);
  luaL_checkstack(L, n + 2, "HookScript");
  for (k = 1; k <= 2; k++) {
    lua_pushvalue(L, lua_upvalueindex(k));
    for (i = 1; i <= n; i++) lua_pushvalue(L, i);
    lua_call(L, n, 0);
  }
  return 0;
}

static int f_HookScript (lua_State *L) {
  uint32_t id = self(L);
  const char *kind = need_script(L, id);
  luaL_checktype(L, 3, LUA_TFUNCTION);
  lua_settop(L, 3);
  get_private(L, id, kind);
  if (lua_isfunction(L, -1)) { lua_insert(L, 3); lua_pushcclosure(L, hooked_script, 2); }
  else lua_pop(L, 1);
  put_script(L, id, kind);
  return 0;
}

/* `RegisterAllEvents' is the list under the number 0. A frame's own events are found by looking. */
static int f_RegisterEvent (lua_State *L) {
  uint32_t id = self(L);
  luaL_checkstring(L, 2);
  lua_settop(L, 2);
  hear(L, id);
  return 0;
}
static int f_UnregisterEvent (lua_State *L) {
  uint32_t id = self(L);
  luaL_checkstring(L, 2);
  lua_settop(L, 2);
  unhear(L, id);
  return 0;
}
static int f_RegisterAllEvents (lua_State *L) { uint32_t id = self(L); lua_pushinteger(L, 0); hear(L, id); return 0; }
static int f_UnregisterAllEvents (lua_State *L) {
  uint32_t id = self(L);
  shelf(L, LV_EVENTS);
  lua_pushnil(L);
  while (lua_next(L, -2)) { lv_charge(L, 1); lua_pop(L, 1); lua_pushvalue(L, -1); unhear(L, id); }
  return 0;
}
static int f_IsEventRegistered (lua_State *L) {
  uint32_t id = self(L);
  int yes;
  luaL_checkstring(L, 2);
  lua_settop(L, 2);
  yes = listeners(L, 0) && find(L, lua_gettop(L), id);
  return flag(L, yes);
}

static int f_Show (lua_State *L) { set_shown(L, self(L), 1); return 0; }
static int f_Hide (lua_State *L) { set_shown(L, self(L), 0); return 0; }
static int f_IsShown (lua_State *L) { return flag(L, FRAME(L, self(L))->shown); }
static int f_IsVisible (lua_State *L) { return flag(L, FRAME(L, self(L))->visible); }

static int f_GetName (lua_State *L) { get_private(L, self(L), "name"); return 1; }
static int f_GetObjectType (lua_State *L) { lua_pushstring(L, KINDS[FRAME(L, self(L))->kind].name); return 1; }
static int f_IsObjectType (lua_State *L) {
  uint32_t id = self(L);
  const char *want = luaL_checkstring(L, 2);
  int region = KINDS[FRAME(L, id)->kind].own == K_REGION;
  return flag(L, strcasecmp(want, KINDS[FRAME(L, id)->kind].name) == 0 || strcasecmp(want, "Region") == 0 ||
              (!region && strcasecmp(want, "Frame") == 0));
}
static int f_GetID (lua_State *L) { lua_pushnumber(L, (lua_Number)FRAME(L, self(L))->wow_id); return 1; }
static int f_SetID (lua_State *L) { uint32_t id = self(L); FRAME(L, id)->wow_id = (int64_t)luaL_checknumber(L, 2); return 0; }

static int f_GetParent (lua_State *L) { push_frame(L, FRAME(L, self(L))->parent); return 1; }
static int f_SetParent (lua_State *L) {
  uint32_t id = self(L), parent = 0, up;
  int depth = 0;
  if (lua_istable(L, 2)) parent = frame_at(L, 2);
  else if (lua_isstring(L, 2)) { get_global(L, lua_tostring(L, 2)); parent = frame_at(L, lua_gettop(L)); }
  for (up = parent; up; up = FRAME(L, up)->parent)
    if (up == id || ++depth >= MAX_NEST) return luaL_error(L, "SetParent: a frame can't be inside itself");
  /* What is inside the frame comes along. */
  if (parent && depth + height(L, id) >= MAX_NEST)
    return luaL_error(L, "SetParent: more than %d frames inside each other", MAX_NEST);
  FRAME(L, id)->parent = parent;
  if (parent && !FRAME(L, parent)->visible) walk(L, id, 0); else walk(L, id, 1);
  return 0;
}

static int f_GetChildren (lua_State *L) {
  uint32_t id = self(L), i, n = lv_of(L)->nframes;
  lua_settop(L, 0);
  lv_charge(L, n >> 2);
  for (i = 1; i <= n; i++)
    if (FRAME(L, i)->parent == id && KINDS[FRAME(L, i)->kind].own != K_REGION) {
      luaL_checkstack(L, 4, "GetChildren");
      push_frame(L, i);
    }
  return lua_gettop(L);
}
static int f_GetNumChildren (lua_State *L) { lua_pushinteger(L, f_GetChildren(L)); return 1; }

static int f_GetFrameStrata (lua_State *L) { self(L); lua_pushliteral(L, "MEDIUM"); return 1; }

static int f_SetAttribute (lua_State *L) {
  uint32_t id = self(L);
  luaL_checkstring(L, 2);
  lua_settop(L, 3);
  lua_pushfstring(L, ".%s", lua_tostring(L, 2));
  lua_pushvalue(L, 3);
  set_private(L, id, lua_tostring(L, 4));
  fire(L, id, "OnAttributeChanged", 2, 2);
  return 0;
}
static int f_GetAttribute (lua_State *L) {
  uint32_t id = self(L);
  luaL_checkstring(L, 2);
  lua_pushfstring(L, ".%s", lua_tostring(L, 2));
  get_private(L, id, lua_tostring(L, -1));
  return 1;
}

/* Click([button [, down]]) */
static int f_Click (lua_State *L) {
  static const char *const STEPS[] = {"PreClick", "OnClick", "PostClick"};
  uint32_t id = self(L);
  int i;
  if (KINDS[FRAME(L, id)->kind].own != K_BUTTON) return luaL_error(L, "%s:Click(): not a button", owner_name(L, id));
  lua_settop(L, 3);
  if (!lua_isstring(L, 2)) { lua_pushliteral(L, "LeftButton"); lua_replace(L, 2); }
  for (i = 0; i < 3; i++) fire(L, id, STEPS[i], 2, 2);
  return 0;
}

static int region (lua_State *L, int kind) {
  uint32_t id = self(L);
  lua_settop(L, 2);
  make(L, kind, id, lua_isstring(L, 2) ? 2 : 0);
  return 1;
}
static int f_CreateTexture (lua_State *L) { return region(L, TEXTURE); }
static int f_CreateFontString (lua_State *L) { return region(L, FONT_STRING); }

static int f_SetText (lua_State *L) {
  uint32_t id = self(L);
  lua_settop(L, 2);
  if (!lua_isnil(L, 2)) luaL_checkstring(L, 2);
  set_private(L, id, "text");
  return 0;
}
static int f_GetText (lua_State *L) { get_private(L, self(L), "text"); return 1; }

/* ---- the text of a tooltip: <name>TextLeft1, <name>TextRight1 and so on ---- */

static int lines_of (lua_State *L, uint32_t id) {
  int n;
  get_private(L, id, "lines");
  n = (int)lua_tointeger(L, -1);
  lua_pop(L, 1);
  return n;
}

/* The font string `side' of line n, made when it is first needed; its text is on top and goes. */
static void set_line (lua_State *L, uint32_t tip, const char *side, int n) {
  char key[32];
  uint32_t line;
  int text = lua_gettop(L);
  snprintf(key, sizeof key, "%s%d", side, n);
  get_private(L, tip, key);
  line = (uint32_t)lua_tointeger(L, -1);
  if (line == 0) {
    if (lua_isnil(L, text)) { lua_settop(L, text - 1); return; }
    lua_pushfstring(L, "%s%s", owner_name(L, tip), key);
    line = make(L, FONT_STRING, tip, lua_gettop(L));
    lua_pushinteger(L, (lua_Integer)line);
    set_private(L, tip, key);
  }
  lua_pushvalue(L, text);
  set_private(L, line, "text");
  lua_settop(L, text - 1);
}

static void add_line (lua_State *L, uint32_t id, int left, int right) {
  int n = lines_of(L, id) + 1;
  luaL_checkstack(L, 12, "tooltip");
  if (n > 64) return;
  if (left) lua_pushvalue(L, left); else lua_pushnil(L);
  set_line(L, id, "TextLeft", n);
  if (right) lua_pushvalue(L, right); else lua_pushnil(L);
  set_line(L, id, "TextRight", n);
  lua_pushinteger(L, n);
  set_private(L, id, "lines");
}

static void clear_lines (lua_State *L, uint32_t id) {
  int n = lines_of(L, id);
  for (; n > 0; n--) {
    lua_pushnil(L); set_line(L, id, "TextLeft", n);
    lua_pushnil(L); set_line(L, id, "TextRight", n);
  }
  lua_pushnil(L);
  set_private(L, id, "lines");
}

static int t_ClearLines (lua_State *L) { clear_lines(L, self(L)); return 0; }
static int t_NumLines (lua_State *L) { lua_pushinteger(L, lines_of(L, self(L))); return 1; }
static int t_AddLine (lua_State *L) { uint32_t id = self(L); luaL_checkstring(L, 2); add_line(L, id, 2, 0); return 0; }
static int t_AddDoubleLine (lua_State *L) {
  uint32_t id = self(L);
  luaL_checkstring(L, 2); luaL_checkstring(L, 3);
  add_line(L, id, 2, 3);
  return 0;
}
static int t_SetText (lua_State *L) {
  uint32_t id = self(L);
  luaL_checkstring(L, 2);
  clear_lines(L, id);
  add_line(L, id, 2, 0);
  set_shown(L, id, 1);
  return 0;
}
static int t_SetOwner (lua_State *L) {
  uint32_t id = self(L);
  if (!lua_istable(L, 2)) return luaL_error(L, "Usage: %s:SetOwner(frame, \"anchor\"[, x, y])", owner_name(L, id));
  if (frame_at(L, 2) == id) return luaL_error(L, "%s:SetOwner(): Can't set owner to self", owner_name(L, id));
  clear_lines(L, id);
  return 0;
}

/* A host's "GameTooltip:SetBagItem": the one table it returns is the lines, each a text or
   {left, right}. */
static int tip_native (lua_State *L) {
  uint32_t id = self(L);
  int n = lv_native(L), lines, i;
  if (n != 1 || !lua_istable(L, -1)) return n;
  lines = lua_gettop(L);
  clear_lines(L, id);
  for (i = 1; i <= 64; i++) {
    lua_rawgeti(L, lines, i);
    if (lua_isnil(L, -1)) break;
    if (lua_istable(L, -1)) {
      lua_rawgeti(L, lines + 1, 1);
      lua_rawgeti(L, lines + 1, 2);
      add_line(L, id, lua_isstring(L, lines + 2) ? lines + 2 : 0, lua_isstring(L, lines + 3) ? lines + 3 : 0);
    }
    else add_line(L, id, lines + 1, 0);
    lua_settop(L, lines);
  }
  set_shown(L, id, 1);
  return 0;
}

#define M(name) {#name, f_##name}
static const lv_fn METHODS[] = {
  M(SetScript), M(GetScript), M(HasScript), M(HookScript), M(RegisterEvent), M(UnregisterEvent),
  M(RegisterAllEvents), M(UnregisterAllEvents), M(IsEventRegistered), M(Show), M(Hide), M(IsShown),
  M(IsVisible), M(GetName), M(GetObjectType), M(IsObjectType), M(GetID), M(SetID), M(GetParent),
  M(SetParent), M(GetChildren), M(GetNumChildren), M(GetFrameStrata), M(SetAttribute), M(GetAttribute),
  M(CreateTexture), M(CreateFontString), M(SetText), M(GetText), M(Click), {NULL, NULL}
};
static const lv_fn TIP_METHODS[] = {
  {"ClearLines", t_ClearLines}, {"NumLines", t_NumLines}, {"AddLine", t_AddLine},
  {"AddDoubleLine", t_AddDoubleLine}, {"SetText", t_SetText}, {"SetOwner", t_SetOwner}, {NULL, NULL}
};

static int silent (lua_State *L) { self(L); return 0; }
static int zero (lua_State *L) { self(L); lua_pushinteger(L, 0); return 1; }
static int unit (lua_State *L) { self(L); lua_pushinteger(L, 1); return 1; }

static lua_CFunction in_table (const lv_fn *f, const char *name) {
  for (; f->name; f++) if (strcmp(f->name, name) == 0) return f->fn;
  return NULL;
}

/* The method a kind's table doesn't have yet: the host's, then ours, then one that does nothing. */
static int method (lua_State *L) {
  lv_vm *v = lv_of(L);
  int kind = (int)lua_tointeger(L, lua_upvalueindex(1)), own = KINDS[kind].own, i;
  const char *name;
  lua_CFunction f = NULL;
  if (lua_type(L, 2) != LUA_TSTRING) return 0;
  name = lua_tostring(L, 2);
  lua_settop(L, 2);
  for (i = 0; i < 2 && f == NULL; i++) {
    int e;
    if (i == 1 && own == K_REGION) break;
    lua_pushfstring(L, "%s:%s", i == 0 ? KINDS[kind].name : "Frame", name);
    e = lv_find_global(v->image, rawtsvalue(L->top - 1));
    if (e >= 0) { lua_pushlightuserdata(L, (void *)(uintptr_t)v->image->entries[e].id); f = own == K_TIP ? tip_native : lv_native; }
  }
  if (f) lua_pushcclosure(L, f, 1);
  else {
    if (own == K_TIP) f = in_table(TIP_METHODS, name);
    if (f == NULL) f = in_table(METHODS, name);
    if (f == NULL) f = in_list(SILENT, name) ? silent : in_list(ZERO, name) ? zero : in_list(ONE, name) ? unit : NULL;
    if (f == NULL) return 0;
    lua_pushcfunction(L, f);
  }
  lua_pushvalue(L, 2);
  lua_pushvalue(L, -2);
  lua_rawset(L, 1);
  return 1;
}
