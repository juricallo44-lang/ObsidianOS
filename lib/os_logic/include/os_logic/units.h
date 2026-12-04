// Unit conversion tables. Every unit maps to a category base unit through an
// affine transform: base = value * scale + offset (offset only for temperature).
#pragma once

namespace oslogic {

enum class UnitCategory { Length = 0, Mass, Temperature, Volume, Speed, Data, Count };

struct UnitDef {
  const char *name;
  const char *symbol;
  double scale;
  double offset;
};

int unitCount(UnitCategory c);
const UnitDef &unitAt(UnitCategory c, int idx);
const char *categoryName(UnitCategory c);
double convertUnit(UnitCategory c, int from, int to, double value);

} // namespace oslogic
