#include "wh_logfmt.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "wh_time.h"

namespace wh {

size_t csvField(const char* in, char* out, size_t cap) {
  if (cap == 0) return 0;
  bool needQuote = false;
  for (const char* p = in; *p; p++)
    if (*p == ',' || *p == '"' || *p == '\n' || *p == '\r') needQuote = true;
  size_t o = 0;
  if (!needQuote) {
    for (const char* p = in; *p && o + 1 < cap; p++) out[o++] = *p;
    out[o] = 0;
    return o;
  }
  if (o + 1 < cap) out[o++] = '"';
  for (const char* p = in; *p; p++) {
    size_t need = (*p == '"') ? 2 : 1;
    if (o + need + 1 >= cap) break;  // keep room for closing quote
    if (*p == '"') out[o++] = '"';
    out[o++] = (*p == '\n' || *p == '\r') ? ' ' : *p;
  }
  if (o + 1 < cap) out[o++] = '"';
  out[o] = 0;
  return o;
}

static const char GPX_TRAILER[] = "  </trkseg></trk>\n</gpx>\n";

const char* gpxTrailer() { return GPX_TRAILER; }
size_t gpxTrailerLen() { return sizeof(GPX_TRAILER) - 1; }

size_t gpxHeader(const char* name, char* out, size_t cap) {
  char safe[40];
  size_t o = 0;
  for (const char* p = name; *p && o + 1 < sizeof safe; p++)
    if (*p != '<' && *p != '>' && *p != '&' && *p != '"') safe[o++] = *p;
  safe[o] = 0;
  int n = snprintf(out, cap,
                   "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                   "<gpx version=\"1.1\" creator=\"Whisper\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n"
                   "  <trk><name>%s</name><trkseg>\n%s",
                   safe, GPX_TRAILER);
  return n < 0 ? 0 : ((size_t)n >= cap ? cap - 1 : (size_t)n);
}

size_t gpxPoint(double lat, double lon, float altM, bool altValid, int64_t t, char* out, size_t cap) {
  char iso[24];
  formatIsoUtc(t, iso, sizeof iso);
  int n;
  if (altValid)
    n = snprintf(out, cap, "    <trkpt lat=\"%.6f\" lon=\"%.6f\"><ele>%.1f</ele><time>%s</time></trkpt>\n", lat, lon,
                 (double)altM, iso);
  else
    n = snprintf(out, cap, "    <trkpt lat=\"%.6f\" lon=\"%.6f\"><time>%s</time></trkpt>\n", lat, lon, iso);
  return n < 0 ? 0 : ((size_t)n >= cap ? cap - 1 : (size_t)n);
}

const char* chatCsvHeader() { return "utc,uptime_s,direction,nick,status,rssi_dbm,snr_db,text\n"; }

size_t chatCsvRow(int64_t t, bool tv, uint32_t up, const char* dir, const char* nick, const char* status, int rssi,
                  float snr, const char* text, char* out, size_t cap) {
  char iso[24] = "";
  if (tv) formatIsoUtc(t, iso, sizeof iso);
  char qn[32], qt[2 * 161 + 4];
  csvField(nick, qn, sizeof qn);
  csvField(text, qt, sizeof qt);
  int n;
  if (strcmp(dir, "RX") == 0)
    n = snprintf(out, cap, "%s,%u,%s,%s,%s,%d,%.1f,%s\n", iso, (unsigned)up, dir, qn, status, rssi, (double)snr, qt);
  else
    n = snprintf(out, cap, "%s,%u,%s,%s,%s,,,%s\n", iso, (unsigned)up, dir, qn, status, qt);
  return n < 0 ? 0 : ((size_t)n >= cap ? cap - 1 : (size_t)n);
}

const char* posCsvHeader() {
  return "utc,uptime_s,who,lat,lon,alt_m,speed_kmh,course_deg,sats,dist_m,bearing_deg,rssi_dbm,snr_db\n";
}

size_t posCsvRow(int64_t t, bool tv, uint32_t up, const char* who, double lat, double lon, float alt, float spd,
                 float crs, int sats, double dist, double brg, int rssi, float snr, char* out, size_t cap) {
  char iso[24] = "";
  if (tv) formatIsoUtc(t, iso, sizeof iso);
  char d[16] = "", b[16] = "", r[12] = "", s[12] = "";
  if (dist >= 0) snprintf(d, sizeof d, "%.0f", dist);
  if (brg >= 0) snprintf(b, sizeof b, "%.0f", brg);
  if (rssi != 0) { snprintf(r, sizeof r, "%d", rssi); snprintf(s, sizeof s, "%.1f", (double)snr); }
  int n = snprintf(out, cap, "%s,%u,%s,%.6f,%.6f,%.1f,%.1f,%.1f,%d,%s,%s,%s,%s\n", iso, (unsigned)up, who, lat, lon,
                   (double)alt, (double)spd, (double)crs, sats, d, b, r, s);
  return n < 0 ? 0 : ((size_t)n >= cap ? cap - 1 : (size_t)n);
}

}  // namespace wh
