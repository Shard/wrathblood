/* One agent's state: its heap and cap, its budget, its natives, and one run from start to end. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "luavm.h"
#include "ldo.h"
#include "lfunc.h"
#include "lgc.h"
#include "lstring.h"
#include "ltable.h"
#include "lvm.h"

lv_vm *lv_of (lua_State *L) { return (lv_vm *)G(L)->ud; }

/* ---- the heap ---- */

/* Lua 5.1 starts a cycle when the heap has grown by its pause, which may be past the cap, and has no
   emergency collection. So near the cap start one while there is room to finish it, then wait until
   half of what it left free has gone, or the collector would never rest. */
static void hurry (lv_vm *v, size_t after) {
  global_State *g = G(v->L);
  if (g->gcstate != GCSpause) { if (v->gc_push) v->gc_push = 2; if (v->gc_push || after > v->max / 8 * 7) g->GCthreshold = 0; return; }
  if (v->gc_push == 2) { v->gc_push = 0; v->gc_at = v->used + (v->max - v->used) / 2; }
  if (after >= v->gc_at) { v->gc_push = 1; g->GCthreshold = 0; }
}

static void *vm_alloc (void *ud, void *p, size_t o, size_t n) {
  lv_vm *v = ud;
  void *q;
  if (n == 0) { free(p); v->used -= o; return NULL; }
  if (n > o && !v->quiet) {
    size_t after = v->used + (n - o);
    if (after > v->max) { v->starved = 1; return NULL; }
    if (after > v->max / 2 && v->L) hurry(v, after);
    /* Memory takes time that no instruction counts: to copy, and later to collect. */
    v->spent += 4 + ((n - o) >> 4);
    if (v->armed && v->spent > v->limit && v->cur) v->cur->hookcount = 1;
  }
  q = realloc(p, n);
  if (q == NULL) {
    if (!v->quiet) return NULL;
    fputs("luavm: out of memory\n", stderr);  /* raising would jump over Blood */
    abort();
  }
  v->used += n - o;
  if (v->used > v->peak) v->peak = v->used;
  return q;
}

void lv_loud (lv_vm *v) {
  G(v->L)->GCthreshold = v->threshold;
  v->quiet = 0;
}

void lv_hush (lv_vm *v) {
  v->quiet = 1;
  v->threshold = G(v->L)->GCthreshold;
  G(v->L)->GCthreshold = MAX_LUMEM;
}

/* ---- the budget ---- */

int lv_halt (lua_State *L) {
  lv_vm *v = lv_of(L);
  switch (v->stop) {
    case LV_BUDGET:
      lua_pushfstring(L, "wrathblood: %s exhausted after %f VM instructions \342\200\224 treating this as a non-terminating loop",
                      v->slow ? "time" : "instruction budget", (lua_Number)v->spent);
      break;
    case LV_LOST: v->lost = 1; lua_pushliteral(L, "session lost"); break;
    default: lua_pushliteral(L, "the Lua state is closing"); break;
  }
  return lua_error(L);
}

unsigned long long *lv_spent (lua_State *L) { return &lv_of(L)->spent; }

/* The budget counts work, and no count is right for all of it. So each unit also stands for some
   time, and a run that takes more ends as well. The clock is the thread's own, which stands still
   while the thread waits for its turn. Only a run of some length is ever timed. */
static void look (lv_vm *v) {
  struct timespec t;
  uint64_t now, units;
  v->look = v->spent + LV_STEP;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  now = (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
  if (v->from == 0) { v->from = now; return; }
  units = (now - v->from) / LV_NS;
  /* 10 ms more for everybody, or one slow native would end a small run. */
  if (units > 10000000 / LV_NS && units - 10000000 / LV_NS > v->limit) { v->stop = LV_BUDGET; v->slow = 1; }
}

void lv_charge (lua_State *L, unsigned long units) {
  lv_vm *v = lv_of(L);
  v->spent += units;
  if (v->quiet) return;
  if (v->stop == 0 && v->armed) {
    if (v->spent > v->limit) v->stop = LV_BUDGET;
    else if (v->spent >= v->look) look(v);
  }
  lv_check(L, v);
}

void lv_add (lua_State *L, unsigned long units) {
  lv_vm *v = lv_of(L);
  v->spent += units;
  if (v->armed && v->spent > v->limit) L->hookcount = 1;
}

/* More than the cap allows was taken where nobody could be told: collect everything, and raise if that isn't enough. */
static void fit (lua_State *L, lv_vm *v) {
  lv_add(L, (unsigned long)(v->used >> 2));
  luaC_fullgc(L);
  if (v->used > v->max) { v->starved = 1; luaD_throw(L, LUA_ERRMEM); }
}

static void on_count (lua_State *L, lua_Debug *ar) {
  lv_vm *v = lv_of(L);
  (void)ar;
  lv_charge(L, LV_STEP);
  if (v->swollen) { v->swollen = 0; if (v->used > v->max) fit(L, v); }
}

void lv_settle (lv_vm *v) {
  v->total += v->spent;
  v->spent = 0; v->look = LV_STEP; v->from = 0; v->slow = 0;
  if (v->stop == LV_BUDGET) v->stop = 0;
}

void lv_arm (lv_vm *v, uint64_t budget) {
  lv_settle(v);
  v->limit = budget; v->armed = 1;
}

void lv_disarm (lv_vm *v) {
  v->armed = 0;
  if (v->stop == LV_BUDGET) v->stop = 0;
}

int lv_quiet (lua_State *L, int on) {
  lv_vm *v = lv_of(L);
  int was = v->quiet;
  v->quiet = (uint8_t)on;
  return was;
}

/* ---- registry slots ---- */

void lv_slot (lua_State *L, int slot) { lua_rawgeti(L, LUA_REGISTRYINDEX, slot); }

void lv_set_slot (lua_State *L, int slot) { lua_rawseti(L, LUA_REGISTRYINDEX, slot); }

void lv_push_code (lua_State *L, Proto *p) {
  Closure *c;
  luaC_checkGC(L);
  c = luaF_newLclosure(L, 0, hvalue(gt(L)));
  c->l.p = p;
  setclvalue(L, L->top, c);
  incr_top(L);
}

/* After a memory error the garbage that caused it is still there, and nothing would collect it: the
   next thing asked for fails before the collector has a turn. */
void lv_feed (lua_State *L) {
  lv_vm *v = lv_of(L);
  if (!v->starved) return;
  lv_charge(L, (unsigned long)(v->used >> 2));
  v->starved = 0;
  luaC_fullgc(L);
}

/* ---- natives ---- */

int lv_ask (lua_State *L, uint32_t id) {
  lv_vm *v = lv_of(L);
  lua_State *was = v->cur;
  size_t held = v->used;
  uint32_t due = 0;
  int32_t n;
  if (v->host == NULL) return luaL_error(L, "no session answers this call");
  v->cur = L;
  lv_hush(v);
  n = v->host((uint64_t)(uintptr_t)v, id, v->ctx);
  lv_loud(v);
  v->cur = was;
  if (v->ui) due = lv_ui_take_due(v);
  lv_add(L, 16 + (v->used > held ? (unsigned long)((v->used - held) >> 4) : 0));
  /* An @export that trapped answers 0 and leaves its code. The session is gone, this state isn't. */
  if (n == 0 && v->trapped && v->trapped() != 0) { v->stop = LV_LOST; return lv_halt(L); }
  if (v->overflow) { v->overflow = 0; return luaL_error(L, "stack overflow (too many results)"); }
  if (v->used > v->max) fit(L, v);
  luaC_checkGC(L);
  if (n < 0) {
    if (lua_isstring(L, -1)) {  /* where the reference's luaL_error would put it */
      luaL_where(L, 1);
      lua_insert(L, -2);
      lua_concat(L, 2);
    }
    return lua_error(L);
  }
  if (n > lua_gettop(L)) n = lua_gettop(L);
  if (v->raised) lv_drain(L, v);
  if (due) lv_ui_after(L, v, id, due);
  return n;
}

int lv_native (lua_State *L) {
  return lv_ask(L, (uint32_t)(uintptr_t)lua_touserdata(L, lua_upvalueindex(1)));
}

/* ---- opening and closing ---- */

static int do_open (lua_State *L) {
  lv_vm *v = lua_touserdata(L, 1);
  lua_pushvalue(L, LUA_GLOBALSINDEX); lv_set_slot(L, LV_GLOBALS);
  lua_pushcfunction(L, lv_traceback); lv_set_slot(L, LV_TRACEBACK);
  lua_pushcfunction(L, lv_heard); lv_set_slot(L, LV_HEARD);
  lv_open_globals(L, v);
  return 0;
}

uint64_t lv_open (uint64_t image, uint64_t max, uint64_t seed) {
  static uint64_t serial;
  const lv_image *g = (const lv_image *)(uintptr_t)image;
  lv_vm *v = calloc(1, sizeof(lv_vm) + (size_t)(g->nglobals / 32) * sizeof(uint32_t));
  lua_State *L;
  if (v == NULL) return 0;
  v->image = g;
  v->max = max;
  v->serial = __atomic_add_fetch(&serial, 1, __ATOMIC_RELAXED);
  v->rng = seed;
  L = lua_newstate(vm_alloc, v);
  if (L == NULL) { free(v); return 0; }
  v->L = v->cur = L;
  G(L)->gcpause = LV_GC_PAUSE;
  G(L)->gcstepmul = LV_GC_SPEED;
  lua_sethook(L, on_count, LUA_MASKCOUNT, LV_STEP);
  if (lua_cpcall(L, do_open, v) != 0) { lua_close(L); free(v); return 0; }
  v->threshold = G(L)->GCthreshold;
  lv_hush(v);
  return (uint64_t)(uintptr_t)v;
}

#define VM(h) ((lv_vm *)(uintptr_t)(h))

void lv_close (uint64_t h) {
  lv_vm *v = VM(h);
  if (v->running) return;  /* asked by one of its own natives: better leaked than gone under it */
  /* Finalizers still run. Without a host and with every step refused they can do no harm. */
  v->host = NULL; v->trapped = NULL;
  if (v->ui) lv_ui_close(v);
  vm_alloc(v, v->frames, v->cap_frames * sizeof(lv_frame), 0);
  v->frames = NULL; v->nframes = v->cap_frames = 0;
  v->stop = LV_CLOSING;
  lua_sethook(v->L, on_count, LUA_MASKCOUNT, 1);
  lv_loud(v);
  lua_close(v->L);
  lv_rows_close(v);
  lv_buf_free(&v->print); lv_buf_free(&v->reply);
  free(v);
}

/* ---- running an agent's code ---- */

struct pieces { const char *part[2]; size_t len[2]; int at; };

static const char *read_piece (lua_State *L, void *ud, size_t *n) {
  struct pieces *p = ud;
  while (p->at < 2) {
    int i = p->at++;
    lv_charge(L, (unsigned long)p->len[i]);  /* about what it takes to compile a byte */
    if (p->len[i]) { *n = p->len[i]; return p->part[i]; }
  }
  *n = 0;
  return NULL;
}

/* Compile head..src as text. The status is lua_load's, the function or the message on top. */
int lv_load_text (lua_State *L, const char *head, const char *src, size_t n, const char *name) {
  struct pieces p;
  if (head[0] == '\0' && n && src[0] == LUA_SIGNATURE[0]) {
    lua_pushliteral(L, "attempt to load a binary chunk (mode is 't')");
    return LUA_ERRSYNTAX;
  }
  p.part[0] = head; p.len[0] = strlen(head);
  p.part[1] = src; p.len[1] = n;
  p.at = 0;
  return lua_load(L, read_piece, &p, name);
}

/* A module that couldn't be read fails at run time, but what is wrong with it is its syntax. */
static int is_syntax (lua_State *L, const char *said, size_t n) {
  size_t k = 0;
  const char *s;
  int yes;
  lv_slot(L, LV_SYNTAX);
  s = lua_isstring(L, -1) ? lua_tolstring(L, -1, &k) : NULL;
  yes = s != NULL && k <= n && memcmp(s, said, k) == 0;
  lua_pop(L, 1);
  return yes;
}

static const char *status_word (int status) {
  switch (status) {
    case LUA_ERRSYNTAX: return "syntax error: ";
    case LUA_ERRMEM: return "memory error: ";
    default: return "runtime error: ";
  }
}

static int outcome (lv_vm *v, int status) {
  if (v->stop) return v->stop;
  return status == 0 ? LV_OK : LV_ERROR;
}

/* Agent.port_call(begin), when the agent's Lua has one. Its errors are its own. */
static int do_port_call (lua_State *L) {
  lua_getfield(L, LUA_GLOBALSINDEX, "Agent");
  if (!lua_istable(L, -1)) return 0;
  lua_getfield(L, -1, "port_call");
  if (!lua_isfunction(L, -1)) return 0;
  lua_pushvalue(L, 1);
  lua_call(L, 1, 0);
  return 0;
}

static void port_call (lv_vm *v, int begin, uint64_t budget) {
  lua_State *L = v->L;
  int top = lua_gettop(L);
  lua_pushcfunction(L, do_port_call);
  lua_pushboolean(L, begin);
  lv_arm(v, budget);
  lv_loud(v);
  lua_pcall(L, 1, 0, 0);
  lv_hush(v);
  if (v->stop == LV_BUDGET) lv_disarm(v);
  lua_settop(L, top);
}

static void begin (lv_buf *b) { b->n = 0; b->work = 0; b->over = 0; }

/* The reply of wrathplus-agent/src/lua.rs, keys in serde_json's order. */
/* Returns whether the reply is what it was meant to be. */
static int write_reply (lv_vm *v, int status, int with_output) {
  lua_State *L = v->L;
  lv_buf *b = &v->reply;
  int retry;
  for (retry = 0; retry < 2; retry++) {
    int slow = b->work > LV_REPLY_WORK;
    begin(b);
    if (status == 0) lv_buf_add(b, "{\"ok\":true", 10);
    else {
      size_t n = 0;
      const char *s = NULL;
      lv_buf_add(b, "{\"error\":", 9);
      if (retry) s = slow ? "the reply takes too long to write" : "the reply is larger than 4 MiB", n = strlen(s);
      else if (lua_isstring(L, -1)) s = lua_tolstring(L, -1, &n);
      if (s == NULL) s = "nil", n = 3;
      { lv_buf t = {0};
        if (!retry) {
          const char *w = status_word(is_syntax(L, s, n) ? LUA_ERRSYNTAX : status);
          lv_buf_add(&t, w, strlen(w));
        }
        lv_buf_add(&t, s, n);
        lv_json_text(b, t.p, t.n);
        if (t.over) b->over = 1;
        lv_buf_free(&t); }
      lv_buf_add(b, ",\"ok\":false", 11);
    }
    if (with_output) {
      size_t at = 0;
      lv_buf_add(b, ",\"output\":[", 11);
      while (!retry && at < v->print.n) {
        size_t n;
        memcpy(&n, v->print.p + at, sizeof n);
        if (at) lv_buf_add(b, ",", 1);
        lv_json_text(b, v->print.p + at + sizeof n, n);
        at += sizeof n + n;
      }
      lv_buf_add(b, "]", 1);
    }
    if (status == 0) {
      const Table *t = hvalue(L->top - 1);
      int i, count = 0;
      const TValue *n = luaH_getstr((Table *)t, luaS_newliteral(L, "n"));
      if (ttisnumber(n)) count = (int)nvalue(n);
      lv_buf_add(b, ",\"values\":[", 11);
      for (i = 1; i <= count && !b->over; i++) {
        if (i > 1) lv_buf_add(b, ",", 1);
        lv_json_value(b, luaH_getnum((Table *)t, i), 0);
      }
      lv_buf_add(b, "]", 1);
    }
    lv_buf_add(b, "}", 1);
    if (!b->over) return !retry;
    status = LUA_ERRRUN;
  }
  return 0;
}

/* The raw value of the global `print': nil while nobody has used it. */
static void raw_print (lua_State *L) {
  lv_slot(L, LV_GLOBALS);
  lua_pushliteral(L, "print");
  lua_rawget(L, -2);
  lua_remove(L, -2);
}

static void set_raw_print (lua_State *L) {
  lv_slot(L, LV_GLOBALS);
  lua_insert(L, -2);
  lua_pushliteral(L, "print");
  lua_insert(L, -2);
  lua_rawset(L, -3);
  lua_pop(L, 1);
}

static int eval (lv_vm *v, const char *src, size_t n, uint64_t budget, int whole) {
  lua_State *L = v->L;
  int status, result;
  lua_settop(L, 0);
  if (whole) {
    /* `print' is captured whatever the agent has put in its place, and that is put back after. */
    raw_print(L); lv_set_slot(L, LV_OLD_PRINT);
    lv_print_fn(L); set_raw_print(L);
    v->capture = 1; v->print.n = 0;
    port_call(v, 1, budget);
  }
  lv_slot(L, LV_TRACEBACK);
  lv_push_code(L, v->image->pack);
  lv_arm(v, budget);
  lv_loud(v);
  status = lv_load_text(L, "return ", src, n, "=agent");
  if (status != 0 && v->stop == 0) {
    lua_settop(L, 2);
    status = lv_load_text(L, "", src, n, "=agent");
  }
  if (status == 0) status = lua_pcall(L, 1, 1, 1);
  lv_hush(v);
  /* A native that port_call(1) asked may have lost the session. Then nothing was even loaded. */
  result = outcome(v, status);
  if (whole && v->stop != LV_LOST) {
    lv_disarm(v);
    port_call(v, 0, budget);
    if (v->stop == LV_LOST) result = LV_LOST;
  }
  if (!write_reply(v, status, whole) && result == LV_OK) result = LV_ERROR;
  if (whole) {
    v->capture = 0;
    lv_buf_free(&v->print);
    lv_slot(L, LV_OLD_PRINT); set_raw_print(L);
    lua_pushnil(L); lv_set_slot(L, LV_OLD_PRINT);
  }
  lv_disarm(v);
  lua_settop(L, 0);
  return result;
}

/* ---- one run ---- */

enum { RUN_EVAL = 0, RUN_READ, RUN_MODULES, RUN_EVENT, RUN_TICK };

/* Run a C function of ours under protection with the `nargs' values on the base stack. */
static int under (lv_vm *v, lua_CFunction f, int nargs, uint64_t budget) {
  lua_State *L = v->L;
  int status;
  lua_pushcfunction(L, f);
  lua_insert(L, 1);
  lv_slot(L, LV_TRACEBACK);
  lua_insert(L, 1);
  lv_arm(v, budget);
  lv_loud(v);
  status = lua_pcall(L, nargs, 0, 1);
  lv_hush(v);
  if (status != 0) lv_record(L, v);
  status = outcome(v, status);
  lv_disarm(v);
  lua_settop(L, 0);
  return status;
}

static int do_modules (lua_State *L) { lv_modules(L, lv_of(L)); return 0; }

static int32_t go (lv_vm *v, uint32_t what, const char *src, size_t n, uint64_t budget) {
  int32_t r;
  switch (what) {
    case RUN_EVAL: r = eval(v, src, n, budget, 1); break;
    case RUN_READ: r = eval(v, src, n, budget, 0); break;
    case RUN_MODULES: lua_settop(v->L, 0); r = under(v, do_modules, 0, budget); break;
    case RUN_EVENT: {  /* the arguments are on the stack; the name goes below them */
      if (!lua_checkstack(v->L, 8)) { lua_settop(v->L, 0); return LV_ERROR; }
      lua_pushlstring(v->L, src, n);
      lua_insert(v->L, 1);
      r = under(v, lv_fire_event, lua_gettop(v->L), budget);
      break;
    }
    default: r = under(v, lv_tick_frames, lua_gettop(v->L), budget); break;  /* (elapsed) */
  }
  return r;
}

void lv_collect (uint64_t h);

static int32_t start (lv_vm *v, uint32_t what, const uint8_t *src, size_t n, uint64_t budget,
                      lv_host host, void *ctx, lv_code trapped) {
  int32_t r;
  if (v->running) return LV_BUSY;  /* a native may not start a run: the session is lent out */
  if (v->lost) return LV_LOST;
  lv_buf_free(&v->reply);
  v->running = 1; v->stop = 0; v->overflow = 0;
  v->total = 0; v->spent = 0; v->depth = 0; v->ran_out = 0; v->in_handler = 0;
  v->each_handler = what >= RUN_EVENT;
  v->host = host; v->ctx = ctx; v->trapped = trapped;
  r = go(v, what, n ? (const char *)src : "", n, budget);
  if (r == LV_OK && v->ran_out) r = LV_BUDGET;
  lv_settle(v);
  v->host = NULL; v->ctx = NULL; v->trapped = NULL;
  v->cur = v->L;
  v->running = 0;
  if (v->starved) { v->starved = 0; lv_collect((uint64_t)(uintptr_t)v); }
  return r;
}

int32_t lv_run (uint64_t h, uint32_t what, const uint8_t *src, size_t n, uint64_t budget, lv_host host, void *ctx) {
  return start(VM(h), what, src, n, budget, host, ctx, NULL);
}

/* Natives go to an exported function and get `session' instead of a closure's context. */
int32_t lv_run_held (uint64_t h, uint32_t what, const uint8_t *src, size_t n, uint64_t budget,
                     lv_host native, lv_code trapped, uint64_t session) {
  return start(VM(h), what, src, n, budget, native, (void *)(uintptr_t)session, trapped);
}

/* ---- numbers about a state ---- */

uint64_t lv_used (uint64_t h) { return VM(h)->used + sizeof(lv_vm); }
uint64_t lv_peak (uint64_t h) { return VM(h)->peak; }
uint64_t lv_spent_by (uint64_t h) { return VM(h)->total; }
/* Visible frames that want to hear of each tick. */
uint32_t lv_updates (uint64_t h) {
  lv_vm *v = VM(h);
  uint32_t i, n = 0;
  if (v->ui) return v->nframes;
  for (i = 0; i < v->nframes; i++) n += v->frames[i].visible && v->frames[i].on_update;
  return n;
}
void lv_set_cap (uint64_t h, uint64_t max) { VM(h)->max = max; }
void lv_set_clock (uint64_t h, double now, int64_t epoch) { VM(h)->now = now; VM(h)->epoch = epoch; }
double lv_now (uint64_t h) { return VM(h)->now; }
void lv_set_gc (uint64_t h, int32_t pause, int32_t mul) {
  G(VM(h)->L)->gcpause = pause; G(VM(h)->L)->gcstepmul = mul;
}

/* A full collection. Only between runs: finalizers are Lua code, and one that raises is dropped. */
static int do_collect (lua_State *L) { lua_gc(L, LUA_GCCOLLECT, 0); return 0; }
void lv_collect (uint64_t h) {
  lv_vm *v = VM(h);
  if (v->running) return;
  v->running = 1;
  lua_pushcfunction(v->L, do_collect);
  lv_arm(v, 1000000);
  lv_loud(v);
  lua_pcall(v->L, 0, 0, 0);
  lv_hush(v);
  lv_disarm(v);
  lua_settop(v->L, 0);
  v->running = 0;
}

/* ---- the reply, and errors of handlers ---- */

uint64_t lv_reply_len (uint64_t h) { return VM(h)->reply.n; }

uint64_t lv_reply_take (uint64_t h, uint8_t *to, size_t cap) {
  lv_buf *b = &VM(h)->reply;
  size_t n = b->n < cap ? b->n : cap;
  if (n) memcpy(to, b->p, n);
  lv_buf_free(b);
  return n;
}

void lv_record (lua_State *L, lv_vm *v) {
  if (v->errors >= LV_ERRORS_MAX) v->errors_lost++;
  else {
    int loud = !v->quiet;
    if (loud) lv_hush(v);  /* there is always room to say what went wrong */
    lv_slot(L, LV_ERRORS);
    if (!lua_istable(L, -1)) { lua_pop(L, 1); lua_newtable(L); lua_pushvalue(L, -1); lv_set_slot(L, LV_ERRORS); }
    if (lua_isstring(L, -2)) lua_pushvalue(L, -2); else lua_pushliteral(L, "UNKNOWN ERROR");
    lua_rawseti(L, -2, (int)++v->errors);
    lua_pop(L, 1);
    if (loud) lv_loud(v);
  }
  lua_pop(L, 1);
}

uint32_t lv_errors (uint64_t h) { return VM(h)->errors + VM(h)->errors_lost; }

/* Moves the first kept error into the reply buffer, as plain text; false when there is none. */
uint32_t lv_errors_next (uint64_t h) {
  lv_vm *v = VM(h);
  lua_State *L = v->L;
  size_t n;
  const char *s;
  uint32_t i;
  if (v->running || v->errors == 0) { v->errors_lost = 0; return 0; }
  lv_slot(L, LV_ERRORS);
  lua_rawgeti(L, -1, 1);
  s = lua_tolstring(L, -1, &n);
  lv_buf_free(&v->reply);
  if (s) lv_buf_add(&v->reply, s, n);
  for (i = 1; i <= v->errors; i++) { lua_rawgeti(L, -2, (int)i + 1); lua_rawseti(L, -3, (int)i); }
  v->errors--;
  lua_pop(L, 2);
  return 1;
}

/* Every function in _G, one name a line, without making the ones nobody has used. */
void lv_global_names (uint64_t h) {
  lv_vm *v = VM(h);
  lua_State *L = v->L;
  const Table *t;
  int i;
  if (v->running) return;
  lv_buf_free(&v->reply);
  lv_slot(L, LV_GLOBALS);
  t = hvalue(L->top - 1);
  for (i = 0; i < sizenode(t); i++) {
    const Node *n = gnode(t, i);
    if (ttisstring(key2tval(n)) && ttisfunction(gval(n))) {
      lv_buf_add(&v->reply, svalue(key2tval(n)), tsvalue(key2tval(n))->len);
      lv_buf_add(&v->reply, "\n", 1);
    }
  }
  lua_pop(L, 1);
  for (i = 0; i < (int)v->image->nglobals; i++) {
    const lv_entry *e = &v->image->entries[i];
    if ((v->given[i / 32] >> (i % 32)) & 1) continue;
    if (e->kind == LV_FN || e->kind == LV_NATIVE || e->kind == LV_ALIAS || (e->kind == LV_ENV_FN && v->modules)) {
      lv_buf_add(&v->reply, getstr(e->name), e->name->tsv.len);
      lv_buf_add(&v->reply, "\n", 1);
    }
  }
}

/* ---- the stack, as a native sees it ----
   Everything below runs while quiet, uses raw access only, and checks its index. */

static const TValue *at (lv_vm *v, int32_t i) {
  lua_State *L = v->cur;
  ptrdiff_t n = L->top - L->base;
  if (i > 0 && i <= n) return L->base + (i - 1);
  if (i < 0 && -(ptrdiff_t)i <= n) return L->top + i;
  return NULL;
}

static int room (lv_vm *v) {
  if (v->overflow || !lua_checkstack(v->cur, 2)) { v->overflow = v->running; return 0; }
  return 1;
}

static void push (lv_vm *v, const TValue *o) {
  lua_State *L = v->cur;
  if (!room(v)) return;
  setobj2s(L, L->top, o);
  L->top++;
}

int32_t lv_count (uint64_t h) { return lua_gettop(VM(h)->cur); }

/* 0 no such value, 1 nil, 2 boolean, 3 number, 4 string, 5 table, 6 function, 7 userdata, 8 thread */
uint32_t lv_kind (uint64_t h, int32_t i) {
  const TValue *o = at(VM(h), i);
  if (o == NULL) return 0;
  switch (ttype(o)) {
    case LUA_TNIL: return 1;
    case LUA_TBOOLEAN: return 2;
    case LUA_TNUMBER: return 3;
    case LUA_TSTRING: return 4;
    case LUA_TTABLE: return 5;
    case LUA_TFUNCTION: return 6;
    case LUA_TTHREAD: return 8;
    default: return 7;
  }
}

/* As lua_isnumber: a number, or text that reads as one. */
uint32_t lv_is_num (uint64_t h, int32_t i) {
  const TValue *o = at(VM(h), i);
  TValue n;
  return o != NULL && luaV_tonumber(o, &n) != NULL;
}

double lv_num (uint64_t h, int32_t i) {
  const TValue *o = at(VM(h), i);
  TValue n;
  o = o ? luaV_tonumber(o, &n) : NULL;
  return o ? nvalue(o) : 0;
}

uint32_t lv_truth (uint64_t h, int32_t i) {
  const TValue *o = at(VM(h), i);
  return o != NULL && !l_isfalse(o);
}

/* The text at i, a number turned into its text in place as lua_tolstring does. */
static const TString *text_at (lv_vm *v, int32_t i) {
  const TValue *o = at(v, i);
  if (o == NULL) return NULL;
  if (ttisnumber(o)) { luaV_tostring(v->cur, (StkId)o); o = at(v, i); }
  return ttisstring(o) ? rawtsvalue(o) : NULL;
}

int64_t lv_text_len (uint64_t h, int32_t i) {
  const TString *s = text_at(VM(h), i);
  return s ? (int64_t)s->tsv.len : -1;
}

uint64_t lv_text_copy (uint64_t h, int32_t i, uint8_t *to, size_t cap) {
  const TString *s = text_at(VM(h), i);
  size_t n = s ? s->tsv.len : 0;
  if (n > cap) n = cap;
  if (n) memcpy(to, getstr(s), n);
  return n;
}

uint32_t lv_text_is (uint64_t h, int32_t i, const uint8_t *s, size_t n) {
  const TValue *o = at(VM(h), i);
  return o != NULL && ttisstring(o) && tsvalue(o)->len == n && (n == 0 || memcmp(svalue(o), s, n) == 0);
}

void lv_push_nil (uint64_t h) { push(VM(h), luaO_nilobject); }
void lv_push_num (uint64_t h, double n) { TValue o; setnvalue(&o, n); push(VM(h), &o); }
void lv_push_bool (uint64_t h, uint32_t b) { TValue o; setbvalue(&o, b != 0); push(VM(h), &o); }

void lv_push_text (uint64_t h, const uint8_t *s, size_t n) {
  lv_vm *v = VM(h);
  if (room(v)) lua_pushlstring(v->cur, n ? (const char *)s : "", n);
}

void lv_push_copy (uint64_t h, int32_t i) {
  const TValue *o = at(VM(h), i);
  TValue keep;
  if (o) { setobj(VM(h)->cur, &keep, o); push(VM(h), &keep); }
  else push(VM(h), luaO_nilobject);
}

void lv_push_table (uint64_t h, uint32_t items, uint32_t fields) {
  lv_vm *v = VM(h);
  if (items > 1u << 16) items = 1u << 16;
  if (fields > 1u << 16) fields = 1u << 16;
  if (room(v)) lua_createtable(v->cur, (int)items, (int)fields);
}

void lv_pop (uint64_t h, uint32_t n) {
  lua_State *L = VM(h)->cur;
  int top = lua_gettop(L);
  lua_settop(L, n > (uint32_t)top ? 0 : top - (int)n);
}

/* t[key] = the value on top, which goes. False when i is no table. */
uint32_t lv_put (uint64_t h, int32_t i, const uint8_t *key, size_t n) {
  lv_vm *v = VM(h);
  lua_State *L = v->cur;
  const TValue *o = at(v, i);
  int ok = o != NULL && ttistable(o) && lua_gettop(L) > 0;
  if (ok && room(v)) {
    Table *t = hvalue(at(v, i));
    TString *k = luaS_newlstr(L, n ? (const char *)key : "", n);
    TValue *slot = luaH_setstr(L, t, k);
    setobj2t(L, slot, L->top - 1);
    luaC_barriert(L, t, L->top - 1);
  }
  if (lua_gettop(L) > 0) L->top--;
  return (uint32_t)ok;
}

uint32_t lv_put_at (uint64_t h, int32_t i, uint32_t n) {
  lv_vm *v = VM(h);
  lua_State *L = v->cur;
  const TValue *o = at(v, i);
  int ok = o != NULL && ttistable(o) && lua_gettop(L) > 0 && n <= 1u << 24;
  if (ok) {
    Table *t = hvalue(o);
    setobj2t(L, luaH_setnum(L, t, (int)n), L->top - 1);
    luaC_barriert(L, t, L->top - 1);
  }
  if (lua_gettop(L) > 0) L->top--;
  return (uint32_t)ok;
}

/* Pushes t[key], or nil. */
void lv_get (uint64_t h, int32_t i, const uint8_t *key, size_t n) {
  lv_vm *v = VM(h);
  const TValue *o = at(v, i);
  TValue got;
  setnilvalue(&got);
  if (o && ttistable(o)) {
    Table *t = hvalue(o);
    setobj(v->cur, &got, luaH_getstr(t, luaS_newlstr(v->cur, n ? (const char *)key : "", n)));
  }
  push(v, &got);
}

void lv_get_at (uint64_t h, int32_t i, uint32_t n) {
  lv_vm *v = VM(h);
  const TValue *o = at(v, i);
  TValue got;
  setnilvalue(&got);
  if (o && ttistable(o)) setobj(v->cur, &got, luaH_getnum(hvalue(o), (int)n));
  push(v, &got);
}

uint64_t lv_len (uint64_t h, int32_t i) {
  const TValue *o = at(VM(h), i);
  if (o == NULL) return 0;
  if (ttistable(o)) return (uint64_t)luaH_getn(hvalue(o));
  return ttisstring(o) ? tsvalue(o)->len : 0;
}

/* Walk a table by slot, so a wrong cursor is only an end and never a raise. Pushes key and value and
   returns the next cursor, or pushes nothing and returns 0. Start from 0; don't add keys meanwhile. */
uint64_t lv_each (uint64_t h, int32_t i, uint64_t cursor) {
  lv_vm *v = VM(h);
  const TValue *o = at(v, i);
  const Table *t;
  TValue k, x;
  if (o == NULL || !ttistable(o)) return 0;
  if (hvalue(o)->leans) lv_row_open(hvalue(o));
  t = hvalue(o);
  for (; cursor < (uint64_t)t->sizearray; cursor++) {
    if (ttisnil(&t->array[cursor])) continue;
    setnvalue(&k, cast_num(cursor + 1));
    setobj(v->cur, &x, &t->array[cursor]);
    push(v, &k); push(v, &x);
    return cursor + 1;
  }
  for (; cursor - (uint64_t)t->sizearray < (uint64_t)sizenode(t); cursor++) {
    const Node *n = gnode(t, cursor - (uint64_t)t->sizearray);
    if (ttisnil(gval(n))) continue;
    setobj(v->cur, &k, key2tval(n));
    setobj(v->cur, &x, gval(n));
    push(v, &k); push(v, &x);
    return cursor + 1;
  }
  return 0;
}

/* The event `name' with the top `nargs' values, heard once the running native has returned. */
void lv_raise (uint64_t h, const uint8_t *name, size_t n, uint32_t nargs) {
  lv_vm *v = VM(h);
  lua_State *L = v->cur;
  uint32_t i, top = (uint32_t)lua_gettop(L);
  if (nargs > top) nargs = top;
  if (v->raised >= 1024 || !lua_checkstack(L, 4)) { lv_pop(h, nargs); return; }
  lua_createtable(L, (int)nargs + 1, 1);
  lua_pushlstring(L, n ? (const char *)name : "", n);
  lua_rawseti(L, -2, 1);
  for (i = 0; i < nargs; i++) { lua_pushvalue(L, -(int)nargs - 1 + (int)i); lua_rawseti(L, -2, (int)i + 2); }
  lua_pushnumber(L, nargs);
  lua_setfield(L, -2, "n");
  lv_slot(L, LV_RAISED);
  if (!lua_istable(L, -1)) { lua_pop(L, 1); lua_newtable(L); lua_pushvalue(L, -1); lv_set_slot(L, LV_RAISED); }
  lua_insert(L, -2);
  lua_rawseti(L, -2, (int)++v->raised);
  lua_pop(L, 1 + (int)nargs);
}
