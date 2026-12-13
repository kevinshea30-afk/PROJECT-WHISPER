#include "wh_nmea.h"

#include <stdlib.h>
#include <string.h>

namespace wh {

static int hexv(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

bool nmeaChecksumOk(const char* s) {
  if (!s || s[0] != '$') return false;
  uint8_t sum = 0;
  const char* p = s + 1;
  while (*p && *p != '*') sum ^= (uint8_t)*p++;
  if (*p != '*') return false;
  int h = hexv(p[1]), l = hexv(p[2]);
  if (h < 0 || l < 0) return false;
  return sum == (uint8_t)((h << 4) | l);
}

bool nmeaParseCoord(const char* v, const char* hemi, double& out) {
  if (!v || !*v || !hemi || !*hemi) return false;
  const char* dot = strchr(v, '.');
  size_t intLen = dot ? (size_t)(dot - v) : strlen(v);
  if (intLen < 3 || intLen > 5) return false;
  for (const char* p = v; *p; p++)
    if (!((*p >= '0' && *p <= '9') || *p == '.')) return false;
  char degs[4] = {0};
  size_t dlen = intLen - 2;
  memcpy(degs, v, dlen);
  double deg = atof(degs);
  double min = atof(v + dlen);
  if (min >= 60.0) return false;
  double r = deg + min / 60.0;
  char h = hemi[0];
  if (h == 'S' || h == 'W') r = -r;
  else if (h != 'N' && h != 'E') return false;
  if ((h == 'N' || h == 'S') && r > 90.0 + 1e-9) return false;
  if ((h == 'N' || h == 'S') && r < -90.0 - 1e-9) return false;
  if (r > 180.0 || r < -180.0) return false;
  out = r;
  return true;
}

bool NmeaParser::feed(char c) {
  if (c == '$') {
    inSentence_ = true;
    len_ = 0;
    buf_[len_++] = c;
    return false;
  }
  if (!inSentence_) return false;
  if (c == '\r' || c == '\n') {
    inSentence_ = false;
    buf_[len_] = 0;
    return process();
  }
  if (len_ >= sizeof(buf_) - 1) {  // overlong -> discard
    inSentence_ = false;
    return false;
  }
  buf_[len_++] = c;
  return false;
}

static int talkerIndex(const char* t) {
  static const char* const T[] = {"GP", "GL", "GA", "BD", "GB", "GQ", "GI", "GN"};
  for (int i = 0; i < 8; i++)
    if (t[0] == T[i][0] && t[1] == T[i][1]) return i;
  return -1;
}

bool NmeaParser::process() {
  lastRmc_ = lastGga_ = false;
  if (len_ < 7) return false;
  if (!nmeaChecksumOk(buf_)) {
    d_.checksumErrors++;
    return false;
  }
  char* star = strchr(buf_, '*');
  *star = 0;
  // split into fields in place (empty fields preserved)
  char* f[24];
  int n = 0;
  char* p = buf_ + 1;
  f[n++] = p;
  while (*p && n < 24) {
    if (*p == ',') {
      *p = 0;
      f[n++] = p + 1;
    }
    p++;
  }
  if (strlen(f[0]) != 5) return false;
  const char* type = f[0] + 2;
  bool ok = false;
  if (!strcmp(type, "RMC")) ok = lastRmc_ = parseRmc(f, n);
  else if (!strcmp(type, "GGA")) ok = lastGga_ = parseGga(f, n);
  else if (!strcmp(type, "GSV")) ok = parseGsv(f, n, f[0]);
  else ok = true;  // valid but unused sentence (GSA, VTG, TXT, ZDA...)
  if (ok) d_.sentencesOk++;
  return ok;
}

static bool parseTime(const char* s, uint8_t& h, uint8_t& m, uint8_t& sec) {
  if (strlen(s) < 6) return false;
  for (int i = 0; i < 6; i++)
    if (s[i] < '0' || s[i] > '9') return false;
  h = (uint8_t)((s[0] - '0') * 10 + (s[1] - '0'));
  m = (uint8_t)((s[2] - '0') * 10 + (s[3] - '0'));
  sec = (uint8_t)((s[4] - '0') * 10 + (s[5] - '0'));
  return h < 24 && m < 60 && sec < 61;
}

bool NmeaParser::parseRmc(char** f, int n) {
  // $xxRMC,hhmmss.ss,A,llll.ll,a,yyyyy.yy,a,x.x,x.x,ddmmyy,x.x,a,m*hh
  if (n < 10) return false;
  uint8_t h, m, s;
  if (parseTime(f[1], h, m, s)) {
    d_.hour = h; d_.minute = m; d_.second = s; d_.timeValid = true;
  }
  const char* date = f[9];
  if (strlen(date) == 6) {
    int dd = (date[0] - '0') * 10 + (date[1] - '0');
    int mm = (date[2] - '0') * 10 + (date[3] - '0');
    int yy = (date[4] - '0') * 10 + (date[5] - '0');
    if (dd >= 1 && dd <= 31 && mm >= 1 && mm <= 12) {
      d_.day = (uint8_t)dd; d_.month = (uint8_t)mm; d_.year = (uint16_t)(yy < 80 ? 2000 + yy : 1900 + yy); d_.dateValid = true;
    }
  }
  bool active = f[2][0] == 'A';
  if (n >= 13 && f[12][0] == 'N') active = false;  // NMEA 2.3+ mode indicator: N = data not valid
  double lat, lon;
  if (active && nmeaParseCoord(f[3], f[4], lat) && nmeaParseCoord(f[5], f[6], lon)) {
    d_.fix = true;
    d_.lat = lat;
    d_.lon = lon;
    d_.speedKmh = f[7][0] ? (float)(atof(f[7]) * 1.852) : 0.0f;
    if (f[8][0]) {
      d_.courseDeg = (float)atof(f[8]);
      d_.courseValid = d_.courseDeg >= 0 && d_.courseDeg < 360.0f;
    } else {
      d_.courseValid = false;
    }
  } else {
    d_.fix = false;
    d_.courseValid = false;
  }
  return true;
}

bool NmeaParser::parseGga(char** f, int n) {
  // $xxGGA,hhmmss.ss,llll.ll,a,yyyyy.yy,a,q,ss,h.h,alt,M,geo,M,,*hh
  if (n < 10) return false;
  d_.fixQuality = (uint8_t)atoi(f[6]);
  d_.satsUsed = (uint8_t)atoi(f[7]);
  if (f[8][0]) d_.hdop = (float)atof(f[8]);
  if (f[9][0] && d_.fixQuality > 0) {
    d_.altM = (float)atof(f[9]);
    d_.altValid = true;
  } else {
    d_.altValid = false;
  }
  if (d_.fixQuality == 0) d_.fix = false;
  return true;
}

bool NmeaParser::parseGsv(char** f, int n, const char* talker) {
  // $xxGSV,numMsg,msgNum,satsInView,...
  if (n < 4) return false;
  int ti = talkerIndex(talker);
  if (ti < 0) return true;
  gsvCount_[ti] = (uint8_t)atoi(f[3]);
  unsigned sum = 0;
  for (int i = 0; i < 8; i++) sum += gsvCount_[i];
  d_.satsInView = (uint8_t)(sum > 255 ? 255 : sum);
  return true;
}

}  // namespace wh
