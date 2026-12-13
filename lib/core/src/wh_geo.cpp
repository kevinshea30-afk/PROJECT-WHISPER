#include "wh_geo.h"

#include <math.h>
#include <stdio.h>

namespace wh {

static constexpr double DEG = 3.14159265358979323846 / 180.0;

double distanceM(double lat1, double lon1, double lat2, double lon2) {
  double p1 = lat1 * DEG, p2 = lat2 * DEG;
  double dp = (lat2 - lat1) * DEG, dl = (lon2 - lon1) * DEG;
  double a = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
  if (a > 1.0) a = 1.0;
  return 2.0 * EARTH_RADIUS_M * atan2(sqrt(a), sqrt(1.0 - a));
}

double norm360(double d) {
  d = fmod(d, 360.0);
  if (d < 0) d += 360.0;
  if (d >= 360.0) d -= 360.0;
  return d;
}

double bearingDeg(double lat1, double lon1, double lat2, double lon2) {
  double p1 = lat1 * DEG, p2 = lat2 * DEG, dl = (lon2 - lon1) * DEG;
  double y = sin(dl) * cos(p2);
  double x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl);
  return norm360(atan2(y, x) / DEG);
}

double relativeBearing(double bearingTrue, double heading) { return norm360(bearingTrue - heading); }

const char* cardinal16(double deg) {
  static const char* const N[16] = {"N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
                                    "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"};
  int i = (int)floor(norm360(deg) / 22.5 + 0.5) & 15;
  return N[i];
}

void formatDistance(double m, Units u, char* out, size_t cap) {
  if (m < 0 || m != m) { snprintf(out, cap, "---"); return; }
  if (u == Units::Imperial) {
    double ft = m / 0.3048;
    double mi = m / 1609.344;
    if (mi < 0.1) snprintf(out, cap, "%d ft", (int)lround(ft));
    else if (mi < 10) snprintf(out, cap, "%.2f mi", mi);
    else if (mi < 1000) snprintf(out, cap, "%.1f mi", mi);
    else snprintf(out, cap, "%d mi", (int)lround(mi));
  } else {
    if (m < 1000) snprintf(out, cap, "%d m", (int)lround(m));
    else if (m < 10000) snprintf(out, cap, "%.2f km", m / 1000);
    else if (m < 1000000) snprintf(out, cap, "%.1f km", m / 1000);
    else snprintf(out, cap, "%d km", (int)lround(m / 1000));
  }
}

void formatSpeed(double kmh, Units u, char* out, size_t cap) {
  if (u == Units::Imperial) snprintf(out, cap, "%.1f mph", kmh / 1.609344);
  else snprintf(out, cap, "%.1f km/h", kmh);
}

void formatAltitude(double m, Units u, char* out, size_t cap) {
  if (u == Units::Imperial) snprintf(out, cap, "%d ft", (int)lround(m / 0.3048));
  else snprintf(out, cap, "%d m", (int)lround(m));
}

void formatLat(double lat, char* out, size_t cap) { snprintf(out, cap, "%.5f %c", fabs(lat), lat >= 0 ? 'N' : 'S'); }
void formatLon(double lon, char* out, size_t cap) { snprintf(out, cap, "%.5f %c", fabs(lon), lon >= 0 ? 'E' : 'W'); }

}  // namespace wh
