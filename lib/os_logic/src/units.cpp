#include "os_logic/units.h"

namespace oslogic {
namespace {
const UnitDef kLength[] = {{"Millimeter", "mm", 0.001, 0}, {"Centimeter", "cm", 0.01, 0}, {"Meter", "m", 1, 0},
                           {"Kilometer", "km", 1000, 0},   {"Inch", "in", 0.0254, 0},    {"Foot", "ft", 0.3048, 0},
                           {"Yard", "yd", 0.9144, 0},      {"Mile", "mi", 1609.344, 0},  {"Nautical mile", "nmi", 1852, 0}};
const UnitDef kMass[] = {{"Milligram", "mg", 1e-6, 0}, {"Gram", "g", 0.001, 0},          {"Kilogram", "kg", 1, 0},
                         {"Tonne", "t", 1000, 0},      {"Ounce", "oz", 0.028349523125, 0}, {"Pound", "lb", 0.45359237, 0},
                         {"Stone", "st", 6.35029318, 0}};
// base = Kelvin
const UnitDef kTemp[] = {{"Celsius", "C", 1, 273.15}, {"Fahrenheit", "F", 5.0 / 9.0, 273.15 - 32.0 * 5.0 / 9.0}, {"Kelvin", "K", 1, 0}};
const UnitDef kVolume[] = {{"Milliliter", "ml", 0.001, 0},        {"Liter", "l", 1, 0},
                           {"Cubic meter", "m3", 1000, 0},        {"Teaspoon (US)", "tsp", 0.00492892159375, 0},
                           {"Tablespoon (US)", "tbsp", 0.01478676478125, 0}, {"Cup (US)", "cup", 0.2365882365, 0},
                           {"Pint (US)", "pt", 0.473176473, 0},   {"Gallon (US)", "gal", 3.785411784, 0},
                           {"Gallon (UK)", "gal UK", 4.54609, 0}};
const UnitDef kSpeed[] = {{"Meter/second", "m/s", 1, 0}, {"Kilometer/hour", "km/h", 1.0 / 3.6, 0},
                          {"Mile/hour", "mph", 0.44704, 0}, {"Knot", "kn", 1852.0 / 3600.0, 0}, {"Foot/second", "ft/s", 0.3048, 0}};
const UnitDef kData[] = {{"Bit", "b", 0.125, 0},          {"Byte", "B", 1, 0},
                         {"Kilobyte", "KB", 1000, 0},     {"Megabyte", "MB", 1e6, 0},
                         {"Gigabyte", "GB", 1e9, 0},      {"Kibibyte", "KiB", 1024, 0},
                         {"Mebibyte", "MiB", 1048576.0, 0}, {"Gibibyte", "GiB", 1073741824.0, 0}};

struct Table {
  const UnitDef *defs;
  int n;
  const char *name;
};
const Table kTables[] = {{kLength, 9, "Length"}, {kMass, 7, "Mass"},   {kTemp, 3, "Temperature"},
                         {kVolume, 9, "Volume"}, {kSpeed, 5, "Speed"}, {kData, 8, "Data"}};
} // namespace

int unitCount(UnitCategory c) { return kTables[(int)c].n; }
const UnitDef &unitAt(UnitCategory c, int idx) { return kTables[(int)c].defs[idx]; }
const char *categoryName(UnitCategory c) { return kTables[(int)c].name; }

double convertUnit(UnitCategory c, int from, int to, double value) {
  const UnitDef &a = unitAt(c, from);
  const UnitDef &b = unitAt(c, to);
  double base = value * a.scale + a.offset;
  return (base - b.offset) / b.scale;
}

} // namespace oslogic
