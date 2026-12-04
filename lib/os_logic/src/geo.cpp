#include "os_logic/geo.h"

#include <math.h>

namespace oslogic {
namespace {
constexpr double kDeg = M_PI / 180.0;
}

double haversineKm(double lat1, double lon1, double lat2, double lon2) {
  double p1 = lat1 * kDeg, p2 = lat2 * kDeg;
  double dp = (lat2 - lat1) * kDeg, dl = (lon2 - lon1) * kDeg;
  double a = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
  return 2 * kEarthRadiusKm * atan2(sqrt(a), sqrt(1 - a));
}

double initialBearingDeg(double lat1, double lon1, double lat2, double lon2) {
  double p1 = lat1 * kDeg, p2 = lat2 * kDeg, dl = (lon2 - lon1) * kDeg;
  double y = sin(dl) * cos(p2);
  double x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl);
  double b = atan2(y, x) / kDeg;
  return fmod(b + 360.0, 360.0);
}

const char *compassPoint16(double b) {
  static const char *const kPts[] = {"N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
                                     "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"};
  b = fmod(fmod(b, 360.0) + 360.0, 360.0);
  int idx = (int)floor((b + 11.25) / 22.5) % 16;
  return kPts[idx];
}

void mercatorProject(double lat, double lon, double &x, double &y) {
  if (lat > 85.0511) lat = 85.0511;
  if (lat < -85.0511) lat = -85.0511;
  x = (lon + 180.0) / 360.0;
  double s = sin(lat * kDeg);
  y = 0.5 - log((1 + s) / (1 - s)) / (4 * M_PI);
}

void mercatorUnproject(double x, double y, double &lat, double &lon) {
  lon = x * 360.0 - 180.0;
  double n = M_PI - 2.0 * M_PI * y;
  lat = atan(sinh(n)) / kDeg;
}

namespace {
const MapCity kMapCities[] = {
    {"Tokyo", "JP", 35.68f, 139.69f, 0},      {"Delhi", "IN", 28.61f, 77.21f, 0},       {"Shanghai", "CN", 31.23f, 121.47f, 0},
    {"Sao Paulo", "BR", -23.55f, -46.63f, 0}, {"Mexico City", "MX", 19.43f, -99.13f, 0}, {"Cairo", "EG", 30.04f, 31.24f, 0},
    {"Mumbai", "IN", 19.08f, 72.88f, 0},      {"Beijing", "CN", 39.90f, 116.41f, 0},    {"Dhaka", "BD", 23.81f, 90.41f, 0},
    {"Osaka", "JP", 34.69f, 135.50f, 1},      {"New York", "US", 40.71f, -74.01f, 0},   {"Karachi", "PK", 24.86f, 67.01f, 0},
    {"Buenos Aires", "AR", -34.60f, -58.38f, 0}, {"Istanbul", "TR", 41.01f, 28.98f, 0}, {"Kolkata", "IN", 22.57f, 88.36f, 1},
    {"Manila", "PH", 14.60f, 120.98f, 0},     {"Lagos", "NG", 6.52f, 3.38f, 0},         {"Rio de Janeiro", "BR", -22.91f, -43.17f, 1},
    {"Tianjin", "CN", 39.34f, 117.36f, 1},    {"Kinshasa", "CD", -4.44f, 15.27f, 1},    {"Guangzhou", "CN", 23.13f, 113.26f, 1},
    {"Los Angeles", "US", 34.05f, -118.24f, 0}, {"Moscow", "RU", 55.76f, 37.62f, 0},    {"Shenzhen", "CN", 22.54f, 114.06f, 1},
    {"Lahore", "PK", 31.55f, 74.34f, 1},      {"Bangalore", "IN", 12.97f, 77.59f, 1},   {"Paris", "FR", 48.86f, 2.35f, 0},
    {"Bogota", "CO", 4.71f, -74.07f, 1},      {"Jakarta", "ID", -6.21f, 106.85f, 0},    {"Chennai", "IN", 13.08f, 80.27f, 1},
    {"Lima", "PE", -12.05f, -77.04f, 1},      {"Bangkok", "TH", 13.76f, 100.50f, 0},    {"Seoul", "KR", 37.57f, 126.98f, 0},
    {"Nagoya", "JP", 35.18f, 136.91f, 2},     {"Hyderabad", "IN", 17.39f, 78.49f, 1},   {"London", "GB", 51.51f, -0.13f, 0},
    {"Tehran", "IR", 35.69f, 51.39f, 1},      {"Chicago", "US", 41.88f, -87.63f, 1},    {"Chengdu", "CN", 30.57f, 104.07f, 1},
    {"Nanjing", "CN", 32.06f, 118.80f, 2},    {"Wuhan", "CN", 30.59f, 114.31f, 1},      {"Ho Chi Minh City", "VN", 10.82f, 106.63f, 1},
    {"Luanda", "AO", -8.84f, 13.23f, 2},      {"Ahmedabad", "IN", 23.02f, 72.57f, 2},   {"Kuala Lumpur", "MY", 3.14f, 101.69f, 1},
    {"Hong Kong", "HK", 22.32f, 114.17f, 1},  {"Riyadh", "SA", 24.71f, 46.68f, 1},      {"Baghdad", "IQ", 33.31f, 44.36f, 1},
    {"Santiago", "CL", -33.45f, -70.67f, 1},  {"Madrid", "ES", 40.42f, -3.70f, 1},      {"Toronto", "CA", 43.65f, -79.38f, 1},
    {"Singapore", "SG", 1.35f, 103.82f, 1},   {"Dar es Salaam", "TZ", -6.79f, 39.21f, 2}, {"Khartoum", "SD", 15.50f, 32.56f, 2},
    {"Johannesburg", "ZA", -26.20f, 28.05f, 1}, {"Barcelona", "ES", 41.39f, 2.17f, 2},  {"St Petersburg", "RU", 59.93f, 30.36f, 1},
    {"Sydney", "AU", -33.87f, 151.21f, 1},    {"Melbourne", "AU", -37.81f, 144.96f, 1}, {"Berlin", "DE", 52.52f, 13.40f, 1},
    {"Rome", "IT", 41.90f, 12.50f, 1},        {"Nairobi", "KE", -1.29f, 36.82f, 1},     {"Addis Ababa", "ET", 9.03f, 38.74f, 1},
    {"Casablanca", "MA", 33.57f, -7.59f, 2},  {"Algiers", "DZ", 36.75f, 3.06f, 2},      {"Accra", "GH", 5.60f, -0.19f, 2},
    {"Dakar", "SN", 14.72f, -17.47f, 2},      {"Cape Town", "ZA", -33.92f, 18.42f, 2},  {"Athens", "GR", 37.98f, 23.73f, 2},
    {"Tirana", "AL", 41.33f, 19.82f, 2},      {"Belgrade", "RS", 44.79f, 20.45f, 2},    {"Bucharest", "RO", 44.43f, 26.10f, 2},
    {"Sofia", "BG", 42.70f, 23.32f, 3},       {"Budapest", "HU", 47.50f, 19.04f, 2},    {"Vienna", "AT", 48.21f, 16.37f, 2},
    {"Prague", "CZ", 50.08f, 14.44f, 2},      {"Warsaw", "PL", 52.23f, 21.01f, 2},      {"Kyiv", "UA", 50.45f, 30.52f, 2},
    {"Stockholm", "SE", 59.33f, 18.07f, 2},   {"Oslo", "NO", 59.91f, 10.75f, 3},        {"Copenhagen", "DK", 55.68f, 12.57f, 3},
    {"Helsinki", "FI", 60.17f, 24.94f, 3},    {"Amsterdam", "NL", 52.37f, 4.90f, 2},    {"Brussels", "BE", 50.85f, 4.35f, 3},
    {"Dublin", "IE", 53.35f, -6.26f, 3},      {"Lisbon", "PT", 38.72f, -9.14f, 2},      {"Zurich", "CH", 47.38f, 8.54f, 3},
    {"Reykjavik", "IS", 64.15f, -21.94f, 3},  {"Dubai", "AE", 25.20f, 55.27f, 1},       {"Doha", "QA", 25.29f, 51.53f, 3},
    {"Tel Aviv", "IL", 32.09f, 34.78f, 3},    {"Kabul", "AF", 34.56f, 69.21f, 2},       {"Tashkent", "UZ", 41.30f, 69.24f, 2},
    {"Almaty", "KZ", 43.24f, 76.89f, 3},      {"Kathmandu", "NP", 27.72f, 85.32f, 3},   {"Colombo", "LK", 6.93f, 79.86f, 3},
    {"Yangon", "MM", 16.87f, 96.20f, 2},      {"Hanoi", "VN", 21.03f, 105.85f, 2},      {"Taipei", "TW", 25.03f, 121.57f, 2},
    {"Ulaanbaatar", "MN", 47.89f, 106.91f, 3}, {"Vladivostok", "RU", 43.12f, 131.89f, 3}, {"Novosibirsk", "RU", 55.01f, 82.93f, 2},
    {"Perth", "AU", -31.95f, 115.86f, 2},     {"Brisbane", "AU", -27.47f, 153.03f, 2},  {"Auckland", "NZ", -36.85f, 174.76f, 2},
    {"Wellington", "NZ", -41.29f, 174.78f, 3}, {"Honolulu", "US", 21.31f, -157.86f, 3}, {"Anchorage", "US", 61.22f, -149.90f, 3},
    {"Vancouver", "CA", 49.28f, -123.12f, 2}, {"Seattle", "US", 47.61f, -122.33f, 2},   {"San Francisco", "US", 37.77f, -122.42f, 2},
    {"Denver", "US", 39.74f, -104.99f, 2},    {"Dallas", "US", 32.78f, -96.80f, 1},     {"Houston", "US", 29.76f, -95.37f, 1},
    {"Miami", "US", 25.76f, -80.19f, 2},      {"Atlanta", "US", 33.75f, -84.39f, 2},    {"Washington", "US", 38.91f, -77.04f, 2},
    {"Montreal", "CA", 45.50f, -73.57f, 2},   {"Havana", "CU", 23.11f, -82.37f, 2},     {"Panama City", "PA", 8.98f, -79.52f, 3},
    {"Caracas", "VE", 10.48f, -66.90f, 2},    {"Quito", "EC", -0.18f, -78.47f, 3},      {"La Paz", "BO", -16.49f, -68.12f, 3},
    {"Montevideo", "UY", -34.90f, -56.16f, 3}, {"Brasilia", "BR", -15.79f, -47.88f, 2}, {"Recife", "BR", -8.05f, -34.88f, 3},
    {"Nuuk", "GL", 64.18f, -51.72f, 3},       {"Antananarivo", "MG", -18.88f, 47.51f, 3}, {"Kampala", "UG", 0.35f, 32.58f, 3},
};
} // namespace

int mapCityCount() { return (int)(sizeof(kMapCities) / sizeof(kMapCities[0])); }
const MapCity &mapCity(int i) { return kMapCities[i]; }

} // namespace oslogic
