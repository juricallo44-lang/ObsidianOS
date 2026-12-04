// Geodesy helpers (WGS-84 sphere approximation) and the offline map city table.
#pragma once
#include <stdint.h>

namespace oslogic {
constexpr double kEarthRadiusKm = 6371.0088;
double haversineKm(double lat1, double lon1, double lat2, double lon2);
double initialBearingDeg(double lat1, double lon1, double lat2, double lon2); // 0..360
const char *compassPoint16(double bearingDeg); // "N", "NNE", ...
// Web-Mercator normalised coordinates: x, y in [0, 1) (y = 0 at ~85 N)
void mercatorProject(double lat, double lon, double &x, double &y);
void mercatorUnproject(double x, double y, double &lat, double &lon);

struct MapCity {
  const char *name;
  const char *country;
  float lat;
  float lon;
  uint8_t tier; // 0 = megacity .. 3 = small
};
int mapCityCount();
const MapCity &mapCity(int i);
} // namespace oslogic
