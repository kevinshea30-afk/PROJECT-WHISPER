#include "wh_time.h"

#include <stdio.h>

namespace wh {

int64_t daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (int64_t)doe - 719468;
}

void civilFromDays(int64_t z, int& y, int& m, int& d) {
  z += 719468;
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const unsigned doe = (unsigned)(z - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const int64_t yy = (int64_t)yoe + era * 400;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  d = (int)(doy - (153 * mp + 2) / 5 + 1);
  m = (int)(mp < 10 ? mp + 3 : mp - 9);
  y = (int)(yy + (m <= 2));
}

int64_t toEpoch(const CivilTime& t) {
  return daysFromCivil(t.year, t.month, t.day) * 86400 + t.hour * 3600 + t.minute * 60 + t.second;
}

CivilTime fromEpoch(int64_t e) {
  CivilTime t{};
  int64_t days = e >= 0 ? e / 86400 : -((-e + 86399) / 86400);
  int64_t rem = e - days * 86400;
  civilFromDays(days, t.year, t.month, t.day);
  t.hour = (int)(rem / 3600);
  t.minute = (int)((rem % 3600) / 60);
  t.second = (int)(rem % 60);
  return t;
}

int weekday(int64_t days) {
  int r = (int)((days + 4) % 7);
  return r < 0 ? r + 7 : r;
}

static int64_t nthSunday(int y, int m, int n) {
  int64_t first = daysFromCivil(y, m, 1);
  int wd = weekday(first);
  int64_t firstSunday = first + ((7 - wd) % 7);
  return firstSunday + 7 * (n - 1);
}

bool usDstActive(int64_t utc, int stdOffsetHours) {
  int64_t localStd = utc + (int64_t)stdOffsetHours * 3600;
  CivilTime t = fromEpoch(localStd);
  int64_t start = nthSunday(t.year, 3, 2) * 86400 + 2 * 3600;  // 02:00 standard time
  int64_t end = nthSunday(t.year, 11, 1) * 86400 + 1 * 3600;   // 02:00 daylight = 01:00 standard
  return localStd >= start && localStd < end;
}

CivilTime localFromUtc(int64_t utc, int offsetQ, bool usDst, bool* dstOut) {
  int64_t off = (int64_t)offsetQ * 900;
  bool dst = usDst && usDstActive(utc, offsetQ / 4);
  if (dst) off += 3600;
  if (dstOut) *dstOut = dst;
  return fromEpoch(utc + off);
}

void formatIsoUtc(int64_t e, char* out, size_t cap) {
  CivilTime t = fromEpoch(e);
  snprintf(out, cap, "%04d-%02d-%02dT%02d:%02d:%02dZ", t.year, t.month, t.day, t.hour, t.minute, t.second);
}

void formatAge(uint32_t s, char* out, size_t cap) {
  if (s < 60) snprintf(out, cap, "%us", (unsigned)s);
  else if (s < 3600) snprintf(out, cap, "%um", (unsigned)(s / 60));
  else if (s < 86400) snprintf(out, cap, "%uh", (unsigned)(s / 3600));
  else snprintf(out, cap, "%ud", (unsigned)(s / 86400));
}

}  // namespace wh
