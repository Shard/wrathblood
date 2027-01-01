/* How far the machine's time of day is from UTC, for the files that are stamped in local time. */
#define _DEFAULT_SOURCE
#define _DARWIN_C_SOURCE
#include <time.h>

/* Days from 1 January 1970 to a date, by Howard Hinnant's algorithm. */
static long long days(long long y, int m, int d) {
  long long era, yoe, doy;
  if (m <= 2) y -= 1;
  era = (y >= 0 ? y : y - 399) / 400;
  yoe = y - era * 400;
  doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

/* Seconds to add to `unix_secs` to get the local time of day. 0 where it can't be told. */
long long lv_utc_offset(long long unix_secs) {
  time_t t = (time_t)unix_secs;
  struct tm tm;
  if (!localtime_r(&t, &tm)) return 0;
  return days(tm.tm_year + 1900LL, tm.tm_mon + 1, tm.tm_mday) * 86400 + tm.tm_hour * 3600 + tm.tm_min * 60
         + tm.tm_sec - unix_secs;
}
