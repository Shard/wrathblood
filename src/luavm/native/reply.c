/* Values as JSON, in the shape and the spelling of WrathPlus's replies
   (crates/wrathplus-agent/src/lua.rs, written by serde_json). It walks tables with raw reads and
   makes no Lua objects, so it can't fail half way. */
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "luavm.h"
#include "ltable.h"

#define NUMBER_WORK 32  /* what printing a number and reading it back is worth in slots */
#define MAX_DEPTH 8
#define MAX_ENTRIES 2000

void lv_buf_add (lv_buf *b, const char *s, size_t n) {
  if (b->over) return;
  if (b->n + n > LV_REPLY_MAX) { b->over = 1; return; }
  if (b->n + n > b->cap) {
    size_t cap = b->cap ? b->cap * 2 : 256;
    char *p;
    while (cap < b->n + n) cap *= 2;
    p = realloc(b->p, cap);
    if (p == NULL) { b->over = 1; return; }
    b->p = p; b->cap = cap;
  }
  if (n) memcpy(b->p + b->n, s, n);
  b->n += n;
}

void lv_buf_free (lv_buf *b) { free(b->p); memset(b, 0, sizeof *b); }

static void add (lv_buf *b, const char *s) { lv_buf_add(b, s, strlen(s)); }

/* The length of the UTF-8 character at s; or, negative, of the longest start of one, which is what
   from_utf8_lossy puts one U+FFFD for. */
static int step (const unsigned char *s, size_t n) {
  unsigned char c = s[0], lo = 0x80, hi = 0xbf;
  int need, i;
  if (c < 0x80) return 1;
  if (c >= 0xc2 && c <= 0xdf) need = 1;
  else if (c >= 0xe0 && c <= 0xef) { need = 2; if (c == 0xe0) lo = 0xa0; if (c == 0xed) hi = 0x9f; }
  else if (c >= 0xf0 && c <= 0xf4) { need = 3; if (c == 0xf0) lo = 0x90; if (c == 0xf4) hi = 0x8f; }
  else return -1;
  for (i = 1; i <= need; i++) {
    if ((size_t)i >= n || s[i] < lo || s[i] > hi) return -i;
    lo = 0x80; hi = 0xbf;
  }
  return need + 1;
}

int lv_utf8 (const char *s, size_t n) {
  size_t i = 0;
  while (i < n) {
    int k = step((const unsigned char *)s + i, n - i);
    if (k < 0) return 0;
    i += (size_t)k;
  }
  return 1;
}

void lv_json_text (lv_buf *b, const char *s, size_t n) {
  size_t i = 0, from = 0;
  lv_buf_add(b, "\"", 1);
  while (i < n) {
    unsigned char c = (unsigned char)s[i];
    char esc[8];
    int k;
    if (c >= 0x20 && c != '"' && c != '\\' && c < 0x80) { i++; continue; }
    if (c >= 0x80) {
      k = step((const unsigned char *)s + i, n - i);
      if (k > 0) { i += (size_t)k; continue; }
      lv_buf_add(b, s + from, i - from);
      lv_buf_add(b, "\xef\xbf\xbd", 3);
      i += (size_t)-k; from = i;
      continue;
    }
    lv_buf_add(b, s + from, i - from);
    switch (c) {
      case '"': add(b, "\\\""); break;
      case '\\': add(b, "\\\\"); break;
      case '\b': add(b, "\\b"); break;
      case '\f': add(b, "\\f"); break;
      case '\n': add(b, "\\n"); break;
      case '\r': add(b, "\\r"); break;
      case '\t': add(b, "\\t"); break;
      default: snprintf(esc, sizeof esc, "\\u%04x", c); add(b, esc); break;
    }
    from = ++i;
  }
  lv_buf_add(b, s + from, n - from);
  lv_buf_add(b, "\"", 1);
}

/* A whole number as mlua gives it, an i64; else the shortest digits that read back the same, laid
   out as ryu does. */
static void number (lv_buf *b, double n) {
  char digits[40], out[64];
  int p, e, len;
  char *d, *exp;
  if (n != n) { add(b, "\"NaN\""); return; }
  if (isinf(n)) { add(b, n > 0 ? "\"inf\"" : "\"-inf\""); return; }
  if (n >= -9223372036854775808.0 && n < 9223372036854775808.0) {
    double whole = (double)(int64_t)n;
    if (memcmp(&whole, &n, sizeof n) == 0) { snprintf(out, sizeof out, "%lld", (long long)n); add(b, out); return; }
  }
  if (n == 0) { add(b, "-0.0"); return; }
  /* 15 digits always come back from a double, so they hold any shorter spelling, with zeros behind
     it. Only the tiniest numbers have fewer digits than that. */
  for (p = fabs(n) < DBL_MIN ? 1 : 15; p <= 17; p++) {
    b->work += NUMBER_WORK;
    snprintf(digits, sizeof digits, "%.*e", p - 1, n);
    if (strtod(digits, NULL) == n) break;
  }
  if (digits[0] == '-') add(b, "-");
  d = digits + (digits[0] == '-');
  exp = strchr(d, 'e');
  e = atoi(exp + 1);
  *exp = '\0';
  if (d[1] == '.') memmove(d + 1, d + 2, strlen(d + 2) + 1);
  len = (int)strlen(d);
  while (len > 1 && d[len - 1] == '0') d[--len] = '\0';
  /* d holds `len' digits, the first of them worth 10^e. */
  if (e >= len - 1 && e < 16) { add(b, d); for (p = len - 1; p < e; p++) add(b, "0"); add(b, ".0"); }
  else if (e >= 0 && e < 16) { lv_buf_add(b, d, (size_t)e + 1); add(b, "."); add(b, d + e + 1); }
  else if (e < 0 && e >= -5) { add(b, "0."); for (p = -1; p > e; p--) add(b, "0"); add(b, d); }
  else {
    lv_buf_add(b, d, 1);
    if (len > 1) { add(b, "."); add(b, d + 1); }
    snprintf(out, sizeof out, "e%s%d", e > 0 ? "+" : "", e);
    add(b, out);
  }
}

/* Raw order of the walk: the array part, then the nodes. A table that was emptied still has all its
   slots, so they are counted. */
static int pairs (lv_buf *b, const Table *t, int from, const TValue **k, const TValue **x, TValue *num) {
  int i = from, found = 0;
  for (; i < t->sizearray && !found; i++)
    if (!ttisnil(&t->array[i])) { setnvalue(num, cast_num(i + 1)); *k = num; *x = &t->array[i]; found = 1; }
  for (; i - t->sizearray < sizenode(t) && !found; i++) {
    const Node *n = gnode(t, i - t->sizearray);
    if (!ttisnil(gval(n))) { *k = key2tval(n); *x = gval(n); found = 1; }
  }
  b->work += (size_t)(i - from);
  return found ? i : 0;
}

typedef struct field { size_t key, len; const TValue *value; int nth; } field;

static int by_key (const char *keys, const field *a, const field *b) {
  size_t n = a->len < b->len ? a->len : b->len;
  int c = memcmp(keys + a->key, keys + b->key, n);
  if (c) return c;
  if (a->len != b->len) return a->len < b->len ? -1 : 1;
  return a->nth - b->nth;
}

/* Merge sort: qsort has no place for the text the fields point into. */
static void sort_fields (const char *keys, field *f, field *spare, int n) {
  int half = n / 2, i = 0, j = half, k = 0;
  if (n < 2) return;
  sort_fields(keys, f, spare, half);
  sort_fields(keys, f + half, spare, n - half);
  while (i < half && j < n) spare[k++] = by_key(keys, &f[i], &f[j]) <= 0 ? f[i++] : f[j++];
  while (i < half) spare[k++] = f[i++];
  while (j < n) spare[k++] = f[j++];
  memcpy(f, spare, (size_t)n * sizeof *f);
}

static void object (lv_buf *b, const Table *t, int count, int depth) {
  lv_buf keys = {0};
  field *f = malloc((size_t)count * 2 * sizeof *f + 1);  /* and as much again to sort with */
  const TValue *k, *x;
  TValue num;
  int at = 0, n = 0, i, first = 1, more = count > MAX_ENTRIES;
  if (f == NULL) { b->over = 1; return; }
  while (n < count && n < MAX_ENTRIES && (at = pairs(b, t, at, &k, &x, &num)) != 0) {
    f[n].key = keys.n;
    if (ttisstring(k)) lv_buf_add(&keys, svalue(k), tsvalue(k)->len);
    else lv_json_value(&keys, k, MAX_DEPTH);
    f[n].len = keys.n - f[n].key;
    f[n].value = x; f[n].nth = n;
    n++;
  }
  if (more) {
    f[n].key = keys.n; f[n].len = 3; f[n].value = NULL; f[n].nth = n;
    lv_buf_add(&keys, "\xe2\x80\xa6", 3);
    n++;
  }
  b->work += keys.work;
  if (keys.over) b->over = 1;
  else {
    sort_fields(keys.p, f, f + n, n);
    lv_buf_add(b, "{", 1);
    for (i = 0; i < n && !b->over; i++) {
      /* Two keys with one spelling: the later one stays, as in a map. */
      if (i + 1 < n && f[i].len == f[i + 1].len && memcmp(keys.p + f[i].key, keys.p + f[i + 1].key, f[i].len) == 0) continue;
      if (!first) lv_buf_add(b, ",", 1);
      first = 0;
      lv_json_text(b, keys.p + f[i].key, f[i].len);
      lv_buf_add(b, ":", 1);
      if (f[i].value) lv_json_value(b, f[i].value, depth + 1); else add(b, "\"truncated\"");
    }
    lv_buf_add(b, "}", 1);
  }
  lv_buf_free(&keys);
  free(f);
}

void lv_json_value (lv_buf *b, const TValue *o, int depth) {
  if (b->work > LV_REPLY_WORK) b->over = 1;
  if (b->over) return;
  switch (ttype(o)) {
    case LUA_TNIL: add(b, "null"); break;
    case LUA_TBOOLEAN: add(b, bvalue(o) ? "true" : "false"); break;
    case LUA_TNUMBER: number(b, nvalue(o)); break;
    case LUA_TSTRING: lv_json_text(b, svalue(o), tsvalue(o)->len); break;
    case LUA_TFUNCTION: add(b, "\"<function>\""); break;
    case LUA_TTHREAD: add(b, "\"<thread>\""); break;
    case LUA_TTABLE: {
      Table *t = hvalue(o);
      const TValue *k, *x;
      TValue num;
      int len, count = 0, at = 0, i;
      if (depth >= MAX_DEPTH) { add(b, "\"<table>\""); break; }
      if (t->leans) lv_row_open(t);
      len = luaH_getn(t);
      while (count <= MAX_ENTRIES && (at = pairs(b, t, at, &k, &x, &num)) != 0) count++;
      if (len > 0 && count == len) {
        lv_buf_add(b, "[", 1);
        for (i = 1; i <= len && i <= MAX_ENTRIES && !b->over; i++) {
          if (i > 1) lv_buf_add(b, ",", 1);
          lv_json_value(b, luaH_getnum(t, i), depth + 1);
        }
        if (len > MAX_ENTRIES) add(b, ",\"\xe2\x80\xa6\"");
        lv_buf_add(b, "]", 1);
      }
      else object(b, t, count, depth);
      break;
    }
    default: add(b, "\"<userdata>\""); break;
  }
}
