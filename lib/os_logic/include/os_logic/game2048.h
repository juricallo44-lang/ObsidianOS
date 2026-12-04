// 2048 engine: 4x4 board of tile values (0 = empty).
#pragma once
#include <stdint.h>

namespace oslogic {

enum class Dir2048 { Left = 0, Right, Up, Down };

struct TileMove {
  int8_t fromR, fromC, toR, toC;
  bool merged; // the destination tile doubled
};

struct Move2048Result {
  bool moved = false;
  uint32_t scoreGained = 0;
  int moveCount = 0;
  TileMove moves[16];
};

struct Board2048 {
  uint32_t cell[4][4] = {{0}};
  uint32_t score = 0;

  Move2048Result move(Dir2048 d);
  bool canMove() const;
  bool hasValue(uint32_t v) const;
  int emptyCount() const;
  // place a 2 (90%) or 4 (10%) into the k-th empty cell; r1, r2 are random numbers
  bool spawn(uint32_t r1, uint32_t r2);
  uint32_t maxTile() const;
};

// Slide + merge one row toward index 0. Returns score gained; `moved` set if changed.
uint32_t slideRow(uint32_t row[4], bool &moved, int8_t srcIndex[4], bool mergedAt[4]);

} // namespace oslogic
