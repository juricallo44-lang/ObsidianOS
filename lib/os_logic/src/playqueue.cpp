#include "os_logic/playqueue.h"

#include <string.h>

namespace oslogic {

void PlayQueue::set(const uint16_t *ids, int n, int start, RandFn rnd) {
  if (n < 0) n = 0;
  if (n > kCap) n = kCap;
  if (start < 0 || start >= n) start = 0;
  if (n == 0) {
    clear();
    return;
  }
  if (rnd) {
    // start track first, the rest shuffled after it
    ids_[0] = ids[start];
    int k = 1;
    for (int i = 0; i < n; ++i)
      if (i != start) ids_[k++] = ids[i];
    n_ = n;
    pos_ = 0;
    shuffleUpcoming(rnd);
  } else {
    memcpy(ids_, ids, (size_t)n * sizeof(uint16_t));
    n_ = n;
    pos_ = start;
  }
}

void PlayQueue::clear() {
  n_ = 0;
  pos_ = 0;
}

bool PlayQueue::insertNext(uint16_t id) {
  if (n_ >= kCap) return false;
  if (n_ == 0) {
    ids_[0] = id;
    n_ = 1;
    pos_ = 0;
    return true;
  }
  int at = pos_ + 1;
  memmove(ids_ + at + 1, ids_ + at, (size_t)(n_ - at) * sizeof(uint16_t));
  ids_[at] = id;
  ++n_;
  return true;
}

bool PlayQueue::append(uint16_t id) {
  if (n_ >= kCap) return false;
  ids_[n_++] = id;
  if (n_ == 1) pos_ = 0;
  return true;
}

bool PlayQueue::remove(int i, bool *currentChanged) {
  if (currentChanged) *currentChanged = false;
  if (i < 0 || i >= n_) return false;
  memmove(ids_ + i, ids_ + i + 1, (size_t)(n_ - i - 1) * sizeof(uint16_t));
  --n_;
  if (i < pos_) {
    --pos_;
  } else if (i == pos_) {
    if (currentChanged) *currentChanged = n_ > 0;
    if (pos_ >= n_) pos_ = n_ > 0 ? n_ - 1 : 0;
  }
  return true;
}

bool PlayQueue::move(int from, int to) {
  if (from < 0 || from >= n_ || to < 0 || to >= n_) return false;
  if (from == to) return true;
  uint16_t v = ids_[from];
  if (from < to) memmove(ids_ + from, ids_ + from + 1, (size_t)(to - from) * sizeof(uint16_t));
  else memmove(ids_ + to + 1, ids_ + to, (size_t)(from - to) * sizeof(uint16_t));
  ids_[to] = v;
  if (pos_ == from) pos_ = to;
  else if (from < pos_ && to >= pos_) --pos_;
  else if (from > pos_ && to <= pos_) ++pos_;
  return true;
}

void PlayQueue::clearUpcoming() {
  if (n_ > 0) n_ = pos_ + 1;
}

void PlayQueue::shuffleUpcoming(RandFn rnd) {
  if (!rnd) return;
  int first = pos_ + 1;
  for (int i = n_ - 1; i > first; --i) {
    int j = first + (int)rnd((uint32_t)(i - first + 1));
    uint16_t t = ids_[i];
    ids_[i] = ids_[j];
    ids_[j] = t;
  }
}

void PlayQueue::setPos(int i) {
  if (i >= 0 && i < n_) pos_ = i;
}

int PlayQueue::step(int dir, Repeat repeat, bool automatic) {
  if (n_ == 0) return -1;
  if (automatic && repeat == Repeat::One) return pos_;
  int n = pos_ + (dir < 0 ? -1 : 1);
  if (n < 0) {
    if (automatic && repeat != Repeat::All) return -1;
    n = repeat == Repeat::All ? n_ - 1 : 0;
  } else if (n >= n_) {
    if (repeat == Repeat::All || !automatic) n = 0;
    else return -1;
  }
  pos_ = n;
  return n;
}

bool PlayQueue::remap(const int32_t *newId, int oldCount) {
  int cur = pos_;
  bool curKept = false;
  int k = 0, newPos = 0;
  for (int i = 0; i < n_; ++i) {
    int32_t m = ids_[i] < oldCount ? newId[ids_[i]] : -1;
    if (i == cur) {
      newPos = k;
      curKept = m >= 0;
    }
    if (m < 0) continue;
    ids_[k++] = (uint16_t)m;
  }
  n_ = k;
  pos_ = k == 0 ? 0 : (newPos < k ? newPos : k - 1);
  return curKept;
}

} // namespace oslogic
