#pragma once
#include <stddef.h>
#include <stdint.h>

namespace wh {

constexpr double EARTH_RADIUS_M = 6371008.8;  // IUGG mean radius

// Great-circle distance (haversine), metres.
double distanceM(double lat1, double lon1, double lat2, double lon2);
// Initial great-circle bearing from point 1 to point 2, degrees true [0,360).
double bearingDeg(double lat1, double lon1, double lat2, double lon2);
// Normalise any angle to [0,360).
double norm360(double deg);
// Bearing relative to own heading, [0,360) clockwise (0 = dead ahead).
double relativeBearing(double bearingTrue, double heading);
// 16-point compass name ("N", "NNE", ...).
const char* cardinal16(double deg);

enum class Units : uint8_t { Imperial = 0, Metric = 1 };
// Human friendly distance: "35 ft", "820 ft", "1.24 mi", "12.5 mi" | "12 m", "850 m", "1.24 km", "12.5 km".
void formatDistance(double metres, Units u, char* out, size_t cap);
// Speed in km/h -> "3.1 mph" / "5.0 km/h".
void formatSpeed(double kmh, Units u, char* out, size_t cap);
// Altitude metres -> "1234 ft" / "376 m".
void formatAltitude(double metres, Units u, char* out, size_t cap);
// Latitude/longitude -> "36.05440 N" style.
void formatLat(double lat, char* out, size_t cap);
void formatLon(double lon, char* out, size_t cap);

}  // namespace wh
