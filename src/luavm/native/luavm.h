/* The Lua host behind the `luavm` package. One lv_vm is one agent's Lua: its own heap with a cap,
   its own instruction budget, and one table of numbered natives that Blood answers.

   Two rules keep Lua's longjmp away from Blood:
   - A native returns a number. When it wants to raise, it leaves the message on the stack and
     returns LV_RAISE; the C frame that called it raises after it has returned.
   - While Blood is on the C stack the state is quiet: the collector does not run and the memory
     cap is not enforced, so nothing Blood can call here is able to raise. The C frame collects,
     and enforces the cap, once Blood has returned.
   Quiet always means both, and only lv_hush and lv_loud change it. A collection runs finalizers,
   which are the agent's code, and nothing could stop that code while the budget looks away. */
#ifndef luavm_h
#define luavm_h

#include <stddef.h>
#include <stdint.h>

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include "lobject.h"
#include "lstate.h"
#include "lv_hooks.h"

#define LV_STEP 10000             /* VM instructions between two looks at the budget */
#define LV_NS 25                  /* and the most time one of them may stand for, some five times the usual */
#define LV_WHOLE 2                /* budgets all handlers of one event or tick have together, */
#define LV_WHOLE_UI 8             /* and those of the game's own interface, where hundreds of frames wait */
#define LV_REPLY_MAX (4u << 20)   /* bytes of one reply, and of what one run may print */
#define LV_REPLY_WORK (8u << 20)  /* and the steps to write it: a slot looked at is one */
#define LV_ERRORS_MAX 32          /* handler errors kept until the host reads them */
#define LV_GC_PAUSE 115           /* measured with WrathPlus's library: 45% less memory than Lua's */
#define LV_GC_SPEED 1600          /* 200 and 200, for 8% more time */
#define LV_RAISE (-1)
#define LV_COLUMNS 28             /* of a row: rows.c */
#define LV_ROW_FIELDS 24          /* a table that gets its own has room for so many */

/* What a run came to. Everything from LV_BUDGET up also escapes every pcall. */
enum { LV_OK = 0, LV_ERROR = 1, LV_BUSY = 2, LV_BUDGET = 3, LV_LOST = 4, LV_CLOSING = 5 };

/* Numbers the shim itself asks the host for, beside the host's own table. */
#define LV_MODULE_SOURCE 0xffffffffu
#define LV_MODULE_LIST 0xfffffffeu

/* And for a state with an interface: see widgets.c. */
enum { LV_UI_STEP = 0x7ffffff0, LV_UI_CUT, LV_UI_EVENT, LV_UI_RAISED, LV_UI_TICK, LV_UI_NAME, LV_UI_TAKE,
       LV_UI_NEXT, LV_UI_LINES, LV_UI_FAILED };

/* Slots of the registry's array part. */
enum {
  LV_GLOBALS = 1, LV_GLOBAL_META, LV_TRACEBACK, LV_HEARD, LV_NEXT, LV_IPAIRS, LV_PRINT, LV_OLD_PRINT,
  LV_ERROR_HANDLER, LV_ERRORS, LV_FRAMES, LV_PRIVATE, LV_EVENTS, LV_KIND_METAS, LV_RAISED, LV_PROXIES, LV_SYNTAX,
  LV_LIB_TABLES  /* and one more for each library */
};

/* `over' is set when something didn't fit, and `work' counts the steps of writing values. */
typedef struct lv_buf { char *p; size_t n, cap, work; int over; } lv_buf;

/* ---- the frozen block (image.c) ---- */

enum { LV_IN_GLOBALS = 0, LV_IN_STRING, LV_IN_TABLE, LV_IN_MATH, LV_IN_COROUTINE, LV_IN_BIT, LV_LIBS };
enum { LV_FN, LV_NATIVE, LV_LIB, LV_NUMBER, LV_TEXT, LV_ALIAS, LV_SELF, LV_ENV_FN };

/* One name of _G or of a library table. */
typedef struct lv_entry {
  TString *name;
  lua_CFunction fn;    /* LV_FN, LV_ENV_FN */
  double num;          /* LV_NUMBER */
  TString *text;       /* LV_TEXT, and the name an LV_ALIAS stands for */
  uint32_t id;         /* LV_NATIVE: its number. LV_LIB: which. */
  uint8_t kind, in, of;
} lv_entry;

typedef struct lv_chunk {
  TString *name;       /* wp.engine */
  TString *global;     /* the global it is preloaded as, or NULL */
  TString *source;     /* its text, when each state compiles its own */
  Proto *code;         /* its code, when every state shares it */
} lv_chunk;

typedef struct lv_image {
  size_t bytes;
  uint32_t nstrings, mask;  TString **hash;       /* chained through tsv.next */
  uint32_t nglobals, nentries; lv_entry *entries; /* the globals first */
  uint32_t find_mask; int32_t *find;              /* global by the address of its name */
  uint32_t first[LV_LIBS], count[LV_LIBS];
  uint32_t nchunks; lv_chunk *chunks;
  uint32_t nnatives;
  Proto *pack;                                    /* the wrapper every chunk of an agent runs in */
  lua_CFunction str_format;
  TString *columns[LV_COLUMNS];                   /* the names of a row's columns, */
  uint32_t column_by; uint8_t column_at[256];     /* and which one a name is: rows.c */
} lv_image;

int lv_find_global (const lv_image *g, const TString *name);      /* its index, or -1 */
const lv_entry *lv_entry_of_fn (const lv_image *g, lua_CFunction fn);

/* ---- one state (vm.c) ---- */

typedef int32_t (*lv_host) (uint64_t vm, uint32_t id, void *ctx);
typedef int32_t (*lv_code) (void);

typedef struct lv_frame {
  int64_t wow_id;
  uint32_t parent;              /* 0: none */
  uint8_t kind, shown, visible, on_update, all_events, due;
} lv_frame;

typedef struct lv_vm {
  lua_State *L;                 /* the main thread */
  lua_State *cur;               /* the coroutine that is running */
  const lv_image *image;
  size_t used, max, peak;
  lu_mem threshold;             /* the collector's, kept here while quiet */
  size_t gc_at;                 /* near the cap: start a cycle at this size */
  uint8_t gc_push;              /* 1: one is asked for, 2: it runs */
  uint8_t starved;              /* the cap has refused something: collect before more is asked */
  uint8_t swollen;              /* tables over rows took more than the cap allows: the next instruction sees to it */
  uint8_t lost;                 /* a native of this session has trapped: no more runs */
  unsigned long long spent, limit;
  unsigned long long look;      /* look at the clock when this much is spent */
  uint64_t from;                /* what the thread's clock said at the first look; 0: none yet */
  uint8_t quiet, armed, stop, running, overflow, capture, modules, in_handler;
  uint8_t slow;                 /* it was time that stopped this run */
  uint8_t each_handler;         /* each script of this run has the whole budget to itself */
  uint8_t ran_out;              /* and one of them used it up */
  uint32_t depth;               /* scripts running inside each other */
  uint32_t late;                /* the frame before the one a tick had no budget left for */
  uint8_t ui;                   /* it has an interface, and no light frames */
  unsigned long long total;     /* spent by the scripts before this one */
  lv_host host; void *ctx; lv_code trapped;
  double now; int64_t epoch;
  uint64_t serial, rng;
  double profile_from;
  lv_buf print, reply;
  union { lv_frame *frames; struct lv_part *part; };  /* the light frames, or the interface's part */
  uint32_t nframes, cap_frames;
  uint32_t raised;              /* events natives have raised and nobody has heard yet */
  uint32_t errors, errors_lost;
  lv_row *rows;                 /* what tables of this state share: rows.c */
  TValue draft[LV_COLUMNS];
  TValue told;                  /* a field read from a row */
  uint32_t given[1];            /* one bit per global of the image: it was in _G once */
} lv_vm;

lv_vm *lv_of (lua_State *L);
void lv_loud (lv_vm *v);
void lv_hush (lv_vm *v);
int lv_halt (lua_State *L);                      /* raise what stopped this run */
#define lv_check(L, v) { if ((v)->stop) lv_halt(L); }
void lv_arm (lv_vm *v, uint64_t budget);
void lv_settle (lv_vm *v);                       /* what comes next has the whole budget again */
void lv_disarm (lv_vm *v);
void lv_feed (lua_State *L);                     /* collect everything, if starved */
int lv_ask (lua_State *L, uint32_t id);          /* call the host */
int lv_native (lua_State *L);
int lv_traceback (lua_State *L);                 /* message handler: text with a stack traceback */
void lv_slot (lua_State *L, int slot);           /* push a registry slot */
void lv_set_slot (lua_State *L, int slot);       /* pop a value into one */
void lv_push_code (lua_State *L, Proto *p);      /* push a function over frozen code */
int lv_load_text (lua_State *L, const char *head, const char *src, size_t n, const char *name);
void lv_record (lua_State *L, lv_vm *v);         /* keep the error on top, and pop it */

/* ---- the rest ---- */
int lv_give (lua_State *L, lv_vm *v, int i);     /* push global i, putting it in _G */
void lv_give_all (lua_State *L, lv_vm *v);
void lv_open_globals (lua_State *L, lv_vm *v);
int lv_is_globals (lua_State *L, lv_vm *v, int i);
void lv_raw_global (lua_State *L, int name);      /* push _G[name] without metamethods; an absolute index */
void lv_print_fn (lua_State *L);                 /* push the one `print' of this state */
void lv_modules (lua_State *L, lv_vm *v);
int lv_heard (lua_State *L);                     /* message handler: tell the seterrorhandler function */
int lv_create_frame (lua_State *L);
int lv_enumerate_frames (lua_State *L);
int lv_frames_for_event (lua_State *L);
int lv_tick_frames (lua_State *L);
int lv_fire_event (lua_State *L);
void lv_drain (lua_State *L, lv_vm *v);

/* The interface (widgets.c). */
void lv_ui_after (lua_State *L, lv_vm *v, uint32_t id, uint32_t due);
uint32_t lv_ui_take_due (lv_vm *v);
int lv_ui_event (lua_State *L);
int lv_ui_tick (lua_State *L);
int lv_ui_global (lua_State *L, int i);
void lv_ui_ungive (lua_State *L, int i);
void lv_ui_give_all (lua_State *L);
void lv_ui_close (lv_vm *v);

/* Rows (rows.c). */
const char *lv_column_name (int i);
int lv_find_columns (lv_image *g);
void lv_rows_close (lv_vm *v);

void lv_buf_add (lv_buf *b, const char *s, size_t n);
void lv_buf_free (lv_buf *b);
void lv_json_text (lv_buf *b, const char *s, size_t n);
void lv_json_value (lv_buf *b, const TValue *o, int depth);
int lv_utf8 (const char *s, size_t n);

/* Functions image.c puts in the frozen list. */
typedef struct lv_fn { const char *name; lua_CFunction fn; } lv_fn;
extern const lv_fn lv_base_fns[], lv_string_fns[], lv_table_fns[], lv_math_fns[], lv_co_fns[], lv_bit_fns[];
extern const lv_fn lv_env_fns[];
extern const char *const lv_aliases[][3];

#endif
