#include "os_logic/metrorun.h"

#include <math.h>

namespace oslogic {
namespace {
uint32_t next(RunState &s) {
  uint32_t x = s.rng;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  s.rng = x ? x : 0x9E3779B9u;
  return s.rng;
}

void spawnPattern(RunState &s, float atZ) {
  uint32_t r = next(s) % 6;
  uint8_t lane = (uint8_t)(next(s) % 3);
  switch (r) {
  case 0: // a train in one lane, coins in another
    runAddObject(s, false, lane, RunObstacle::Train, atZ, 14.0f, 0);
    for (int i = 0; i < 5; ++i) runAddObject(s, true, (uint8_t)((lane + 1) % 3), RunObstacle::Train, atZ + i * 2.5f, 0, 0);
    break;
  case 1: // two trains: one free lane
    runAddObject(s, false, lane, RunObstacle::Train, atZ, 12.0f, 0);
    runAddObject(s, false, (uint8_t)((lane + 1) % 3), RunObstacle::Train, atZ + 4.0f, 12.0f, 0);
    break;
  case 2: // low barrier with a coin arc over it
    runAddObject(s, false, lane, RunObstacle::LowBarrier, atZ, 1.0f, 0);
    for (int i = 0; i < 5; ++i) {
      float t = (i - 2) / 2.0f;
      runAddObject(s, true, lane, RunObstacle::Train, atZ - 5.0f + i * 2.5f, 0, 1.6f * (1.0f - t * t));
    }
    break;
  case 3: // high barrier across two lanes
    runAddObject(s, false, lane, RunObstacle::HighBarrier, atZ, 1.0f, 0);
    runAddObject(s, false, (uint8_t)((lane + 2) % 3), RunObstacle::HighBarrier, atZ, 1.0f, 0);
    break;
  case 4: // coin line
    for (int i = 0; i < 8; ++i) runAddObject(s, true, lane, RunObstacle::Train, atZ + i * 2.0f, 0, 0);
    break;
  default: // mixed barriers
    runAddObject(s, false, lane, RunObstacle::LowBarrier, atZ, 1.0f, 0);
    runAddObject(s, false, (uint8_t)((lane + 1) % 3), RunObstacle::HighBarrier, atZ + 6.0f, 1.0f, 0);
    break;
  }
}
} // namespace

bool runAddObject(RunState &s, bool coin, uint8_t lane, RunObstacle type, float z, float len, float height) {
  for (auto &o : s.objs) {
    if (!o.active) {
      o.active = true;
      o.coin = coin;
      o.lane = lane;
      o.type = type;
      o.z = z;
      o.len = len;
      o.height = height;
      return true;
    }
  }
  return false;
}

void runReset(RunState &s, uint32_t seed) {
  s = RunState();
  for (auto &o : s.objs) o.active = false;
  s.rng = seed ? seed : 1u;
}

bool runAirborne(const RunState &s) { return s.jumpT > 0; }
bool runSliding(const RunState &s) { return s.slideT > 0; }

void runStep(RunState &s, RunInput in) {
  if (s.dead) return;
  switch (in) {
  case RunInput::Left:
    if (s.lane > 0) --s.lane;
    break;
  case RunInput::Right:
    if (s.lane < 2) ++s.lane;
    break;
  case RunInput::Jump:
    if (s.jumpT <= 0) {
      s.jumpT = kRunJumpTime;
      s.slideT = 0;
    }
    break;
  case RunInput::Slide:
    if (s.slideT <= 0) {
      s.slideT = kRunSlideTime;
      s.jumpT = 0;
    }
    break;
  default: break;
  }
  // lane animation: 8 lanes/s
  float target = (float)s.lane;
  float dx = target - s.laneX;
  float stepX = 8.0f * kRunStep;
  if (fabsf(dx) <= stepX) s.laneX = target;
  else s.laneX += dx > 0 ? stepX : -stepX;

  if (s.jumpT > 0) s.jumpT -= kRunStep;
  if (s.slideT > 0) s.slideT -= kRunStep;

  float dz = s.speed * kRunStep;
  s.distance += dz;
  ++s.ticks;
  if (s.speed < kRunMaxSpeed) s.speed += 0.15f * kRunStep; // +0.15 u/s every second

  int playerLane = (int)lroundf(s.laneX);
  for (auto &o : s.objs) {
    if (!o.active) continue;
    o.z -= dz;
    if (o.z + o.len < -2.0f) {
      o.active = false;
      continue;
    }
    if (o.lane != playerLane) continue;
    bool overlap = o.z <= 0.6f && o.z + o.len >= -0.6f;
    if (!overlap) continue;
    if (o.coin) {
      bool reach = o.height < 0.8f || s.jumpT > 0; // arc coins need a jump
      if (reach) {
        ++s.coins;
        o.active = false;
      }
      continue;
    }
    switch (o.type) {
    case RunObstacle::Train: s.dead = true; break;
    case RunObstacle::LowBarrier:
      if (s.jumpT <= 0) s.dead = true;
      break;
    case RunObstacle::HighBarrier:
      if (s.slideT <= 0) s.dead = true;
      break;
    }
  }
  // keep spawning ahead
  while (s.spawnZ < s.distance + 90.0f) {
    spawnPattern(s, s.spawnZ - s.distance);
    s.spawnZ += 22.0f + (float)(next(s) % 12);
  }
}

uint32_t runScore(const RunState &s) { return (uint32_t)s.distance + s.coins * 10u; }

} // namespace oslogic
