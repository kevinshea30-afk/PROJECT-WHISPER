#pragma once
#include <stddef.h>
#include <stdint.h>

namespace wh {

struct CivilTime {
  int year; int month; int day; int hour; int minute; int second;
};

// Days since 1970-01-01 for a proleptic Gregorian date (Howard Hinnant's algorithm).
int64_t daysFromCivil(int y, int m, int d);
void civilFromDays(int64_t z, int& y, int& m, int& d);
int64_t toEpoch(const CivilTime& t);
CivilTime fromEpoch(int64_t epoch);
int weekday(int64_t days);  // 0 = Sunday

// True if US daylight saving time is in effect for a standard-time offset (hours, e.g. -5 for Eastern).
// Rule since 2007: starts 2nd Sunday of March 02:00 local standard, ends 1st Sunday of Nov 02:00 local daylight.
bool usDstActive(int64_t utcEpoch, int stdOffsetHours);
// Local time from UTC: offset in quarter hours (e.g. -20 = UTC-5) plus optional US DST.
CivilTime localFromUtc(int64_t utcEpoch, int offsetQuarterHours, bool usDst, bool* dstOut = nullptr);
// ISO-8601 UTC "2026-12-13T20:15:00Z"
void formatIsoUtc(int64_t epoch, char* out, size_t cap);
// "12s", "4m", "2h", "3d"
void formatAge(uint32_t seconds, char* out, size_t cap);

}  // namespace wh
