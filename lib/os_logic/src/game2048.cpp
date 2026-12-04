#include "os_logic/game2048.h"

namespace oslogic {

uint32_t slideRow(uint32_t row[4], bool &moved, int8_t srcIndex[4], bool mergedAt[4]) {
  // srcIndex[i] = destination of source cell i (-1 if empty)
  uint32_t out[4] = {0, 0, 0, 0};
  bool merged[4] = {false, false, false, false};
  uint32_t gained = 0;
  int w = 0;
  for (int i = 0; i < 4; ++i) {
    srcIndex[i] = -1;
    mergedAt[i] = false;
  }
  for (int i = 0; i < 4; ++i) {
    if (!row[i]) continue;
    if (w > 0 && out[w - 1] == row[i] && !merged[w - 1]) {
      out[w - 1] *= 2;
      merged[w - 1] = true;
      gained += out[w - 1];
      srcIndex[i] = (int8_t)(w - 1);
    } else {
      out[w] = row[i];
      srcIndex[i] = (int8_t)w;
      ++w;
    }
  }
  moved = false;
  for (int i = 0; i < 4; ++i) {
    if (out[i] != row[i]) moved = true;
    row[i] = out[i];
    mergedAt[i] = merged[i];
  }
  return gained;
}

Move2048Result Board2048::move(Dir2048 d) {
  Move2048Result res;
  for (int line = 0; line < 4; ++line) {
    int rr[4], cc[4];
    for (int k = 0; k < 4; ++k) {
      switch (d) {
      case Dir2048::Left: rr[k] = line; cc[k] = k; break;
      case Dir2048::Right: rr[k] = line; cc[k] = 3 - k; break;
      case Dir2048::Up: rr[k] = k; cc[k] = line; break;
      case Dir2048::Down: rr[k] = 3 - k; cc[k] = line; break;
      }
    }
    uint32_t row[4];
    for (int k = 0; k < 4; ++k) row[k] = cell[rr[k]][cc[k]];
    bool moved = false;
    int8_t dest[4];
    bool mergedAt[4];
    uint32_t g = slideRow(row, moved, dest, mergedAt);
    res.scoreGained += g;
    if (moved) res.moved = true;
    for (int k = 0; k < 4; ++k) {
      cell[rr[k]][cc[k]] = row[k];
      if (dest[k] >= 0 && res.moveCount < 16) {
        TileMove &m = res.moves[res.moveCount++];
        m.fromR = (int8_t)rr[k];
        m.fromC = (int8_t)cc[k];
        m.toR = (int8_t)rr[dest[k]];
        m.toC = (int8_t)cc[dest[k]];
        m.merged = mergedAt[dest[k]];
      }
    }
  }
  score += res.scoreGained;
  return res;
}

bool Board2048::canMove() const {
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c) {
      if (!cell[r][c]) return true;
      if (c < 3 && cell[r][c] == cell[r][c + 1]) return true;
      if (r < 3 && cell[r][c] == cell[r + 1][c]) return true;
    }
  return false;
}

bool Board2048::hasValue(uint32_t v) const {
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c)
      if (cell[r][c] == v) return true;
  return false;
}

int Board2048::emptyCount() const {
  int n = 0;
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c)
      if (!cell[r][c]) ++n;
  return n;
}

bool Board2048::spawn(uint32_t r1, uint32_t r2) {
  int n = emptyCount();
  if (!n) return false;
  int k = (int)(r1 % (uint32_t)n);
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c)
      if (!cell[r][c] && k-- == 0) {
        cell[r][c] = (r2 % 10 == 0) ? 4 : 2;
        return true;
      }
  return false;
}

uint32_t Board2048::maxTile() const {
  uint32_t m = 0;
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c)
      if (cell[r][c] > m) m = cell[r][c];
  return m;
}

} // namespace oslogic
