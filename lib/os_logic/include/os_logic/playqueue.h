// PlayQueue — the music player's "up next" list: track ids in play order with
// the position of the current one. Handles repeat (off / all / one), shuffle
// of the upcoming part, play-next / add-to-queue, reordering and removal while
// keeping the current track where it is, and remapping ids after a library
// rescan. Pure logic: no allocation, no I/O.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace oslogic {

enum class Repeat : uint8_t { Off = 0, All = 1, One = 2 };

class PlayQueue {
public:
  static constexpr int kCap = 512;
  using RandFn = uint32_t (*)(uint32_t n); // uniform in [0, n)

  // Replaces the queue with ids[0..n) and makes `start` current (clamped).
  // With rnd, everything but the start track is shuffled after it.
  void set(const uint16_t *ids, int n, int start, RandFn rnd = nullptr);
  void clear();

  int count() const { return n_; }
  int pos() const { return n_ ? pos_ : -1; }
  uint16_t at(int i) const { return ids_[i]; }
  int current() const { return n_ ? (int)ids_[pos_] : -1; }

  bool insertNext(uint16_t id); // right after the current track
  bool append(uint16_t id);
  // Removes entry i. Removing the current track makes the following one
  // current (or the previous one at the end); returns true when the current
  // track changed so the caller can start the new one.
  bool remove(int i, bool *currentChanged = nullptr);
  bool move(int from, int to); // the current track keeps playing wherever it lands
  void clearUpcoming();        // keeps the tracks up to and including the current one
  void shuffleUpcoming(RandFn rnd);
  void setPos(int i);

  // Next/previous position for a skip (automatic = the track ended by itself).
  // Repeat::One only repeats on automatic advance; Repeat::All wraps. Returns
  // the new position (also made current) or -1 when playback should stop.
  int step(int dir, Repeat repeat, bool automatic);

  // After a rescan: newId[oldId] is the new id or -1 when the track is gone.
  // Gone entries are dropped; returns true when the current one survived.
  bool remap(const int32_t *newId, int oldCount);

private:
  uint16_t ids_[kCap] = {};
  int n_ = 0;
  int pos_ = 0;
};

} // namespace oslogic
