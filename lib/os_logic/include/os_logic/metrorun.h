// Metro Run: deterministic 3-lane endless-runner simulation stepped at a fixed
// 60 Hz. Distances are in world units; z = distance ahead of the player.
#pragma once
#include <stdint.h>

namespace oslogic {

enum class RunObstacle : uint8_t { Train = 0, LowBarrier, HighBarrier };
enum class RunInput : uint8_t { None = 0, Left, Right, Jump, Slide };

struct RunObject {
  bool active;
  bool coin;
  uint8_t lane;
  RunObstacle type;
  float z;      // distance ahead of the player
  float len;    // depth extent (trains are long)
  float height; // coins: vertical offset for arcs
};

struct RunState {
  static constexpr int kMaxObjects = 48;
  RunObject objs[kMaxObjects];
  int lane = 1;          // 0..2 target lane
  float laneX = 1.0f;    // animated lane position
  float jumpT = 0;       // > 0 while airborne (seconds remaining)
  float slideT = 0;      // > 0 while sliding
  float speed = 12.0f;   // units per second
  float distance = 0;
  uint32_t coins = 0;
  uint32_t ticks = 0;
  float spawnZ = 40.0f;  // next pattern spawn distance (absolute)
  bool dead = false;
  uint32_t rng = 0x12345678u;
};

void runReset(RunState &s, uint32_t seed);
void runStep(RunState &s, RunInput in); // advance 1/60 s
uint32_t runScore(const RunState &s);    // distance + coins x 10
bool runAirborne(const RunState &s);
bool runSliding(const RunState &s);
// Place a single object (used by tests and pattern spawning). Returns false if full.
bool runAddObject(RunState &s, bool coin, uint8_t lane, RunObstacle type, float z, float len, float height);

constexpr float kRunStep = 1.0f / 60.0f;
constexpr float kRunJumpTime = 0.7f;
constexpr float kRunSlideTime = 0.7f;
constexpr float kRunMaxSpeed = 32.0f;

} // namespace oslogic
