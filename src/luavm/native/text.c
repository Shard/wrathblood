/* The client's own string and clock functions, from crates/wrathplus-ui/src/script/
   {stdlib_strings,stdlib_time,stdlib}.rs and civil.rs. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "luavm.h"

/* The work is on C strings, which end at the first NUL. */
static const char *c_string (lua_State *L, int i, size_t *n) {
  const char *s = luaL_checklstring(L, i, n);
  *n = strlen(s);
  lv_charge(L, (unsigned long)(*n >> 3));
  return s;
}

/* strstr, whose worst case is the one length times the other, with that work counted. */
static const char *search (lua_State *L, const char *s, size_t n, const char *p, size_t k) {
  const char *last = s + n;
  while (n >= k) {
    const char *hit = memchr(s, *p, n - k + 1);
    size_t i = 1;
    if (hit == NULL) return NULL;
    while (i < k && hit[i] == p[i]) i++;
    if (i == k) return hit;
    lv_charge(L, (unsigned long)(1 + (i >> 3)));
    s = hit + 1;
    n = (size_t)(last - s);
  }
  return NULL;
}

/* The client rounds to the nearest whole number, halves to even. */
static double whole (lua_State *L, int i) { return rint(luaL_optnumber(L, i, 0)); }

/* Which bytes a set such as strsplit's names, so that a long set costs no more than a short one. */
static void byte_set (lua_State *L, int i, const char *otherwise, char in[256]) {
  const char *s = otherwise;
  size_t n;
  if (s == NULL || !lua_isnoneornil(L, i)) s = c_string(L, i, &n);
  memset(in, 0, 256);
  while (*s) in[(unsigned char)*s++] = 1;
}

#define has(in, c) (in[(unsigned char)(c)])

int lv_strtrim (lua_State *L) {
  size_t n, from = 0;
  const char *s = c_string(L, 1, &n);
  char in[256];
  byte_set(L, 2, " \t\r\n", in);
  if (n == 0 || (!has(in, s[0]) && !has(in, s[n - 1]))) { lua_settop(L, 1); return 1; }
  while (from < n && has(in, s[from])) from++;
  while (n > from && has(in, s[n - 1])) n--;
  lua_pushlstring(L, s + from, n - from);
  return 1;
}

int lv_strsplit (lua_State *L) {
  size_t n, i, from = 0;
  const char *s;
  double limit;
  int out = 0;
  char in[256];
  byte_set(L, 1, NULL, in);
  s = c_string(L, 2, &n);
  limit = whole(L, 3);
  if ((limit == 0 || limit > 1) && n) {
    for (i = 0; i < n; i++) {
      if (!has(in, s[i])) continue;
      if (out >= 7000 || !lua_checkstack(L, 3)) return luaL_error(L, "strsplit(): Stack overflow");
      lua_pushlstring(L, s + from, i - from);
      lv_add(L, 4);
      from = i + 1;
      if (++out == limit - 1) break;
    }
  }
  lua_pushlstring(L, s + from, n - from);
  return out + 1;
}

/* lua_concat of the top n values without __concat. */
static int concat (lua_State *L, int n) {
  int i, bad = 0;
  for (i = 0; i < n && n > 1 && !bad; i++) if (!lua_isstring(L, -1 - i)) bad = -1 - i;
  if (bad == -1 && !lua_isstring(L, -2)) bad = -2;
  if (bad) {
    lua_pushfstring(L, "attempt to concatenate a %s value", luaL_typename(L, bad));
    return lua_error(L);
  }
  lua_concat(L, n);
  return 1;
}

int lv_strjoin (lua_State *L) {
  size_t n;
  int i, args = lua_gettop(L);
  luaL_checklstring(L, 1, &n);
  if (n == 0) return concat(L, args);
  if (args < 2) { lua_pushliteral(L, ""); return 1; }
  luaL_checkstack(L, 2 * args, "strjoin");
  for (i = 2; i <= args; i++) {
    if (i > 2) lua_pushvalue(L, 1);
    lua_pushvalue(L, i);
  }
  return concat(L, 2 * (args - 1) - 1);
}

int lv_strconcat (lua_State *L) { return concat(L, lua_gettop(L)); }

int lv_strreplace (lua_State *L) {
  size_t n, k, r;
  const char *s = c_string(L, 1, &n), *find = c_string(L, 2, &k), *with = c_string(L, 3, &r), *hit;
  const char *end = s + n;
  double count = whole(L, 4);
  luaL_Buffer b;
  size_t room = 0x1000;  /* the client writes into a buffer of this size */
  int hits = 0;
  luaL_buffinit(L, &b);
  while (k && (count == 0 || hits < count) && (hit = search(L, s, (size_t)(end - s), find, k)) != NULL) {
    size_t m = (size_t)(hit - s);
    if (m > room) m = room;
    luaL_addlstring(&b, s, m); room -= m;
    m = r < room ? r : room;
    luaL_addlstring(&b, with, m); room -= m;
    s = hit + k;
    hits++;
    lv_charge(L, 1);
  }
  if (hits == 0) { lua_settop(L, 1); lua_pushinteger(L, 0); return 2; }
  { size_t m = strlen(s); luaL_addlstring(&b, s, m < room ? m : room); }
  luaL_pushresult(&b);
  lua_pushinteger(L, hits);
  return 2;
}

int lv_strlenutf8 (lua_State *L) {
  size_t n, i;
  int count = 0;
  const char *s = luaL_checklstring(L, 1, &n);
  lv_charge(L, (unsigned long)(n >> 3));
  for (i = 0; i < n; i++) if (((unsigned char)s[i] & 0xc0) != 0x80) count++;
  lua_pushinteger(L, count);
  return 1;
}

/* string.format, with the client's "%2$s" for the second argument. A format with one is turned
   into the plain kind, its arguments put in the order they are asked for. */
int lv_format (lua_State *L) {
  size_t n;
  const char *f = luaL_checklstring(L, 1, &n), *p, *end = f + n;
  int args = lua_gettop(L) - 1, positional = 0, plain = 0, picked = 0, i;
  luaL_Buffer b;
  lv_charge(L, (unsigned long)(n >> 3));
  for (p = f; p + 1 < end && !(p[0] == '%' && p[1] >= '0' && p[1] <= '9'); p++) ;
  if (p + 1 >= end) return lv_of(L)->image->str_format(L);
  /* First which kinds there are, then the arguments, then the text: a luaL_Buffer keeps its pieces
     on the stack, so nothing else may be pushed while it is open. */
  for (p = f; p < end; p++) {
    const char *q;
    if (*p != '%') continue;
    if (p + 1 < end && p[1] == '%') { p++; continue; }
    for (q = p + 1; q < end && *q >= '0' && *q <= '9'; q++) ;
    if (q < end && q > p + 1 && *q == '$') { positional = 1; p = q; } else plain = 1;
    /* A % before the conversion is another item to the loops below, so it can't be let through. */
    while (++p < end && *p != '%' && !(*p && strchr("diouxXeEfgGqscp", *p))) ;
    if (p >= end || *p == '%') return luaL_error(L, "invalid conversion in format string");
  }
  if (!positional) return lv_of(L)->image->str_format(L);
  if (plain) return luaL_error(L, "cannot mix positional and sequential arguments in format string");
  for (p = f; p < end; p++) {
    long i = 0;
    if (*p != '%') continue;
    if (p + 1 < end && p[1] == '%') { p++; continue; }
    picked++;
    for (p++; p < end && *p != '$'; p++) if (i < 100000) i = i * 10 + (*p - '0');
    luaL_checkstack(L, 4, "format");
    if (i >= 1 && i <= args) lua_pushvalue(L, (int)i + 1); else lua_pushnil(L);
  }
  luaL_buffinit(L, &b);
  for (p = f; p < end; p++) {
    luaL_addchar(&b, *p);
    if (*p != '%') continue;
    if (p[1] == '%') { luaL_addchar(&b, '%'); p++; continue; }
    while (++p < end && *p != '$') ;
  }
  luaL_pushresult(&b);
  lua_replace(L, 1);
  /* They take the place of the arguments as they came. */
  for (i = 0; i < picked; i++) { lua_pushvalue(L, args + 2 + i); lua_replace(L, 2 + i); }
  lua_settop(L, 1 + picked);
  return lv_of(L)->image->str_format(L);
}

/* ---- time and date, in UTC: a process with thousands of agents has no one local time ---- */

typedef struct civil { long long year; int month, day, hour, min, sec, wday, yday; } civil;

static long long floor_div (long long a, long long b) { return a / b - (a % b < 0); }

/* Howard Hinnant's days-from-civil and its inverse: years count from March. */
static long long days_from (long long y, int m, int d) {
  long long era, yoe, doy;
  if (m <= 2) y--;
  era = floor_div(y, 400);
  yoe = y - era * 400;
  doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

static civil from_unix (long long t) {
  civil c;
  long long days = floor_div(t, 86400), rem = t - days * 86400, z = days + 719468;
  long long era = floor_div(z, 146097), doe = z - era * 146097;
  long long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  long long doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153, w = (days + 4) % 7;
  c.day = (int)(doy - (153 * mp + 2) / 5 + 1);
  c.month = (int)(mp < 10 ? mp + 3 : mp - 9);
  c.year = yoe + era * 400 + (c.month <= 2);
  c.hour = (int)(rem / 3600); c.min = (int)(rem % 3600 / 60); c.sec = (int)(rem % 60);
  c.wday = (int)(w < 0 ? w + 7 : w);
  c.yday = (int)(days - days_from(c.year, 1, 1) + 1);
  return c;
}

static long long now (lua_State *L) {
  return lv_of(L)->epoch;  /* the host's word: the same input gives the same answers */
}

static long long date_field (lua_State *L, const char *key, int missing) {
  double n;
  lua_getfield(L, 1, key);
  if (!lua_isnumber(L, -1)) {
    if (missing < 0) luaL_error(L, "field '%s' missing in date table", key);
    lua_pop(L, 1);
    return missing;
  }
  n = rint(lua_tonumber(L, -1));
  lua_pop(L, 1);
  return n >= -2147483648.0 && n <= 2147483647.0 ? (long long)n : -2147483648LL;
}

int lv_time (lua_State *L) {
  long long sec, min, hour, day, month, year, t;
  if (lua_isnoneornil(L, 1)) { lua_pushnumber(L, (lua_Number)now(L)); return 1; }
  luaL_checktype(L, 1, LUA_TTABLE);
  sec = date_field(L, "sec", 0); min = date_field(L, "min", 0); hour = date_field(L, "hour", 12);
  day = date_field(L, "day", -1); month = date_field(L, "month", -1); year = date_field(L, "year", -1);
  month += year * 12 - 1;
  year = floor_div(month, 12);
  t = (days_from(year, (int)(month - year * 12) + 1, 1) + day - 1) * 86400 + hour * 3600 + min * 60 + sec;
  if (t < 0 || t > 2147483647LL) lua_pushnil(L); else lua_pushnumber(L, (lua_Number)t);
  return 1;
}

int lv_difftime (lua_State *L) { lua_pushnumber(L, luaL_checknumber(L, 1) - luaL_optnumber(L, 2, 0)); return 1; }

static void put (lua_State *L, const char *key, long long n) { lua_pushnumber(L, (lua_Number)n); lua_setfield(L, -2, key); }

int lv_date (lua_State *L) {
  static const char *const DAYS[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
  static const char *const MONTHS[] = {"January", "February", "March", "April", "May", "June", "July", "August",
    "September", "October", "November", "December"};
  const char *f = luaL_optstring(L, 1, "%c");
  double when = lua_isnoneornil(L, 2) ? (double)now(L) : luaL_checknumber(L, 2);
  civil c;
  luaL_Buffer b;
  if (!(fabs(when) < 1e15)) return luaL_error(L, "bad argument #2 to 'date' (out of range)");
  c = from_unix((long long)when);
  if (*f == '!') f++;  /* UTC, which it is */
  if (strcmp(f, "*t") == 0) {
    lua_createtable(L, 0, 9);
    put(L, "year", c.year); put(L, "month", c.month); put(L, "day", c.day);
    put(L, "hour", c.hour); put(L, "min", c.min); put(L, "sec", c.sec);
    put(L, "wday", c.wday + 1); put(L, "yday", c.yday);
    lua_pushboolean(L, 0); lua_setfield(L, -2, "isdst");
    return 1;
  }
  luaL_buffinit(L, &b);
  for (; *f; f++) {
    char s[96];
    long long yy = c.year % 100;
    if (yy < 0) yy += 100;
    if (*f != '%') { luaL_addchar(&b, *f); continue; }
    if (*++f == '\0') { luaL_addchar(&b, '%'); break; }
    lv_charge(L, 64);
    switch (*f) {
      case 'a': snprintf(s, sizeof s, "%.3s", DAYS[c.wday]); break;
      case 'A': snprintf(s, sizeof s, "%s", DAYS[c.wday]); break;
      case 'b': case 'h': snprintf(s, sizeof s, "%.3s", MONTHS[c.month - 1]); break;
      case 'B': snprintf(s, sizeof s, "%s", MONTHS[c.month - 1]); break;
      case 'c': snprintf(s, sizeof s, "%.3s %.3s %2d %02d:%02d:%02d %lld", DAYS[c.wday], MONTHS[c.month - 1],
                         c.day, c.hour, c.min, c.sec, c.year); break;
      case 'd': snprintf(s, sizeof s, "%02d", c.day); break;
      case 'H': snprintf(s, sizeof s, "%02d", c.hour); break;
      case 'I': snprintf(s, sizeof s, "%02d", c.hour % 12 ? c.hour % 12 : 12); break;
      case 'j': snprintf(s, sizeof s, "%03d", c.yday); break;
      case 'm': snprintf(s, sizeof s, "%02d", c.month); break;
      case 'M': snprintf(s, sizeof s, "%02d", c.min); break;
      case 'p': snprintf(s, sizeof s, "%s", c.hour < 12 ? "AM" : "PM"); break;
      case 'S': snprintf(s, sizeof s, "%02d", c.sec); break;
      case 'w': snprintf(s, sizeof s, "%d", c.wday); break;
      case 'x': snprintf(s, sizeof s, "%02d/%02d/%02lld", c.month, c.day, yy); break;
      case 'X': snprintf(s, sizeof s, "%02d:%02d:%02d", c.hour, c.min, c.sec); break;
      case 'y': snprintf(s, sizeof s, "%02lld", yy); break;
      case 'Y': snprintf(s, sizeof s, "%lld", c.year); break;
      case '%': snprintf(s, sizeof s, "%%"); break;
      default: snprintf(s, sizeof s, "%%%c", *f); break;
    }
    luaL_addstring(&b, s);
  }
  luaL_pushresult(&b);
  return 1;
}
