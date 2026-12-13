#pragma once
// Text formats for SD-card logs (CSV + GPX 1.1). Pure functions so they can be unit-tested off-device.
#include <stddef.h>
#include <stdint.h>

namespace wh {

// RFC 4180 CSV field quoting. Returns bytes written (excluding NUL), truncates safely.
size_t csvField(const char* in, char* out, size_t cap);

// GPX: a file is header + N track points + trailer. To append, overwrite the trailer with point + trailer.
size_t gpxHeader(const char* trackName, char* out, size_t cap);
size_t gpxPoint(double lat, double lon, float altM, bool altValid, int64_t utcEpoch, char* out, size_t cap);
const char* gpxTrailer();      // "  </trkseg></trk>\n</gpx>\n"
size_t gpxTrailerLen();

// Chat log CSV header + row.
const char* chatCsvHeader();
size_t chatCsvRow(int64_t utcEpoch, bool timeValid, uint32_t uptimeS, const char* dir, const char* nick,
                  const char* status, int rssi, float snr, const char* text, char* out, size_t cap);
// Position log (own + peer) CSV
const char* posCsvHeader();
size_t posCsvRow(int64_t utcEpoch, bool timeValid, uint32_t uptimeS, const char* who, double lat, double lon,
                 float altM, float speedKmh, float courseDeg, int sats, double distM, double brgDeg, int rssi, float snr,
                 char* out, size_t cap);

}  // namespace wh
