#include "Game2048App.h"

#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "AudioService.h"
#include "Settings.h"
#include "os_logic/game2048.h"

namespace {
using oslogic::Board2048;
using oslogic::Dir2048;

constexpr int kUndo = 10;
constexpr lv_coord_t kBoard = 280;
constexpr lv_coord_t kGap = 8;
constexpr lv_coord_t kCell = (kBoard - 5 * kGap) / 4; // 60
constexpr uint32_t kSlideMs = 120;

struct Saved {
  uint32_t magic;
  Board2048 board;
  uint8_t won;
};
constexpr uint32_t kMagic = 0x32303438; // "2048"

lv_coord_t cellPos(int i) { return (lv_coord_t)(kGap + i * (kCell + kGap)); }

class Game2048App : public AppBase {
public:
  AppId id() const override { return AppId::Game2048; }
  const char *title() const override { return "2048"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    best_ = (uint32_t)Settings::getInt("g2048", "best", 0);
    Ui::header(root, "2048", LV_SYMBOL_REFRESH,
               [](void *ud) {
                 Ui::confirm("New game", "Start over? The current board will be lost.", "New game",
                             [](void *u) { static_cast<Game2048App *>(u)->newGame(); }, ud, true);
               },
               this);
    // score row and board stacked below the header: 48 + 2 + 58 + 8 + 280 = 396,
    // leaving room for the hint line above the home bar
    constexpr lv_coord_t kTopH = 58;
    lv_obj_t *top = Ui::row(root, 8);
    lv_obj_set_size(top, kBoard, kTopH);
    lv_obj_set_pos(top, (320 - kBoard) / 2, Ui::kHeaderH + 2);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    scoreLbl_ = Kit::valueCard(top, "Score", "0", true);
    bestLbl_ = Kit::valueCard(top, "Best", "0", false);
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(top); ++i) {
      lv_obj_t *card = lv_obj_get_child(top, (int32_t)i);
      lv_obj_set_flex_grow(card, 1);
      lv_obj_set_height(card, kTopH);
      lv_obj_set_style_pad_ver(card, 6, 0);
    }
    undoBtn_ = Ui::button(top, "Undo", false, [](void *ud) { static_cast<Game2048App *>(ud)->undo(); }, this);
    lv_obj_set_height(undoBtn_, kTopH);

    board_ = lv_obj_create(root);
    lv_obj_remove_style_all(board_);
    lv_obj_add_style(board_, Theme::tile(), 0);
    lv_obj_set_style_radius(board_, 14, 0);
    lv_obj_set_size(board_, kBoard, kBoard);
    lv_obj_set_pos(board_, (320 - kBoard) / 2, Ui::kHeaderH + 2 + kTopH + 8);
    lv_obj_clear_flag(board_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(board_, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(board_, LV_OBJ_FLAG_CLICKABLE);
    KIT_EVENT(board_, Game2048App, onGesture, LV_EVENT_GESTURE);
    lv_color_t slot = lv_color_mix(Theme::pal().bg, Theme::pal().tile, 110);
    for (int r = 0; r < 4; ++r)
      for (int c = 0; c < 4; ++c) {
        lv_obj_t *s = lv_obj_create(board_);
        lv_obj_remove_style_all(s);
        lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(s, slot, 0);
        lv_obj_set_style_radius(s, 10, 0);
        lv_obj_set_size(s, kCell, kCell);
        lv_obj_set_pos(s, cellPos(c), cellPos(r));
        lv_obj_clear_flag(s, LV_OBJ_FLAG_CLICKABLE);
      }
    hint_ = Ui::label(root, "Swipe to move the tiles", Theme::small());
    lv_obj_align(hint_, LV_ALIGN_BOTTOM_MID, 0, -6);

    Saved sv;
    if (Settings::getBlob("g2048", "board", &sv, sizeof(sv)) == sizeof(sv) && sv.magic == kMagic &&
        sv.board.canMove()) {
      game_ = sv.board;
      won_ = sv.won != 0;
      rebuild(false, nullptr);
    } else {
      newGame();
    }
  }

  void onPause() override {
    settle();
    save();
  }
  void onDestroy() override { onPause(); }

  void onGesture(lv_event_t *) {
    lv_indev_t *in = lv_indev_get_act();
    if (!in) return;
    lv_dir_t d = lv_indev_get_gesture_dir(in);
    lv_indev_wait_release(in);
    Dir2048 dir;
    switch (d) {
    case LV_DIR_LEFT: dir = Dir2048::Left; break;
    case LV_DIR_RIGHT: dir = Dir2048::Right; break;
    case LV_DIR_TOP: dir = Dir2048::Up; break;
    case LV_DIR_BOTTOM: dir = Dir2048::Down; break;
    default: return;
    }
    doMove(dir);
  }

private:
  Board2048 game_;
  Board2048 undo_[kUndo];
  int undoCount_ = 0;
  uint32_t best_ = 0;
  bool won_ = false;
  bool over_ = false;
  bool bestDirty_ = false;
  lv_obj_t *board_ = nullptr;
  lv_obj_t *scoreLbl_ = nullptr;
  lv_obj_t *bestLbl_ = nullptr;
  lv_obj_t *undoBtn_ = nullptr;
  lv_obj_t *hint_ = nullptr;
  lv_obj_t *tiles_[4][4] = {{nullptr}};
  lv_timer_t *settleTimer_ = nullptr;
  oslogic::Move2048Result pending_;
  bool spawnedNew_ = false;
  int spawnR_ = -1, spawnC_ = -1;

  void newGame() {
    settle();
    game_ = Board2048();
    game_.spawn(Kit::randBelow(0xFFFFFFFFu), Kit::randBelow(0xFFFFFFFFu));
    game_.spawn(Kit::randBelow(0xFFFFFFFFu), Kit::randBelow(0xFFFFFFFFu));
    undoCount_ = 0;
    won_ = false;
    over_ = false;
    rebuild(false, nullptr);
    save();
  }

  void save() {
    Saved sv;
    sv.magic = kMagic;
    sv.board = game_;
    sv.won = won_ ? 1 : 0;
    Settings::setBlob("g2048", "board", &sv, sizeof(sv));
    if (bestDirty_) Settings::setInt("g2048", "best", (int32_t)best_);
    bestDirty_ = false;
  }

  static int log2v(uint32_t v) {
    int n = 0;
    while (v > 1) {
      v >>= 1;
      ++n;
    }
    return n;
  }

  // Colour ramp from the tile colour towards the accent by log2(value).
  static lv_color_t tileColor(uint32_t v) {
    int l = log2v(v);
    if (l > 11) return lv_color_hex(0x2A2D36);
    lv_opa_t mix = (lv_opa_t)(40 + l * 19); // 2 -> 59, 2048 -> 249
    return lv_color_mix(Theme::pal().accent, Theme::pal().tile, mix);
  }

  lv_obj_t *makeTile(int r, int c, uint32_t v) {
    lv_obj_t *t = lv_obj_create(board_);
    lv_obj_remove_style_all(t);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(t, tileColor(v), 0);
    lv_obj_set_style_radius(t, 10, 0);
    lv_obj_set_size(t, kCell, kCell);
    lv_obj_set_pos(t, cellPos(c), cellPos(r));
    lv_obj_clear_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_transform_pivot_x(t, kCell / 2, 0);
    lv_obj_set_style_transform_pivot_y(t, kCell / 2, 0);
    lv_obj_t *l = lv_label_create(t);
    lv_label_set_text_fmt(l, "%lu", (unsigned long)v);
    const lv_font_t *f = v < 100 ? Theme::font28() : v < 10000 ? Theme::font20() : Theme::font16();
    lv_obj_set_style_text_font(l, f, 0);
    bool light = lv_color_brightness(tileColor(v)) > 150;
    lv_obj_set_style_text_color(l, light ? lv_color_hex(0x15171C) : lv_color_white(), 0);
    lv_obj_center(l);
    return t;
  }

  static void zoomAnim(lv_obj_t *t, int32_t from, int32_t to, uint32_t ms, uint32_t delay, bool overshoot,
                       bool playback = false) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, t);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_time(&a, ms);
    lv_anim_set_delay(&a, delay);
    lv_anim_set_exec_cb(&a, [](void *o, int32_t v) {
      lv_obj_t *t = static_cast<lv_obj_t *>(o);
      // LVGL 8.3 repaints only the new zoomed box: wipe the old (larger) one too
      lv_obj_invalidate(lv_obj_get_parent(t));
      lv_obj_set_style_transform_zoom(t, (lv_coord_t)v, 0);
    });
    if (overshoot) lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
    if (playback) lv_anim_set_playback_time(&a, ms); // pop out and back
    lv_anim_start(&a);
  }

  // Rebuild all tile objects from the board; `res` adds merge pops.
  void rebuild(bool animate, const oslogic::Move2048Result *res) {
    for (int r = 0; r < 4; ++r)
      for (int c = 0; c < 4; ++c) {
        if (tiles_[r][c]) lv_obj_del(tiles_[r][c]);
        tiles_[r][c] = game_.cell[r][c] ? makeTile(r, c, game_.cell[r][c]) : nullptr;
      }
    if (animate && res) {
      for (int i = 0; i < res->moveCount; ++i) {
        const oslogic::TileMove &m = res->moves[i];
        if (m.merged && tiles_[m.toR][m.toC]) zoomAnim(tiles_[m.toR][m.toC], 256, 300, 80, 0, false, true);
      }
    }
    if (animate && spawnR_ >= 0 && tiles_[spawnR_][spawnC_]) {
      // zoom 1, not 0: LVGL inverts the zoom (65536 / zoom) when redrawing
      lv_obj_set_style_transform_zoom(tiles_[spawnR_][spawnC_], 1, 0);
      zoomAnim(tiles_[spawnR_][spawnC_], 1, 256, 160, 40, true);
    }
    lv_label_set_text_fmt(scoreLbl_, "%lu", (unsigned long)game_.score);
    if (game_.score > best_) {
      best_ = game_.score;
      bestDirty_ = true; // written in save() to spare the flash
    }
    lv_label_set_text_fmt(bestLbl_, "%lu", (unsigned long)best_);
    if (undoCount_) lv_obj_clear_state(undoBtn_, LV_STATE_DISABLED);
    else lv_obj_add_state(undoBtn_, LV_STATE_DISABLED);
  }

  void doMove(Dir2048 dir) {
    if (over_) return;
    settle();
    Board2048 before = game_;
    oslogic::Move2048Result res = game_.move(dir);
    if (!res.moved) return;
    if (undoCount_ == kUndo) {
      memmove(&undo_[0], &undo_[1], sizeof(Board2048) * (kUndo - 1));
      --undoCount_;
    }
    undo_[undoCount_++] = before;
    // remember where the new tile lands (the only empty->filled cell after spawning)
    Board2048 afterMove = game_;
    game_.spawn(Kit::randBelow(0xFFFFFFFFu), Kit::randBelow(0xFFFFFFFFu));
    spawnR_ = spawnC_ = -1;
    for (int r = 0; r < 4; ++r)
      for (int c = 0; c < 4; ++c)
        if (!afterMove.cell[r][c] && game_.cell[r][c]) {
          spawnR_ = r;
          spawnC_ = c;
        }
    if (res.scoreGained) AudioService::playTone(600 + (uint16_t)(log2v(res.scoreGained) * 60), 30, 40);
    // slide the existing objects, then rebuild when the slide is over
    for (int i = 0; i < res.moveCount; ++i) {
      const oslogic::TileMove &m = res.moves[i];
      lv_obj_t *t = tiles_[m.fromR][m.fromC];
      if (!t || (m.fromR == m.toR && m.fromC == m.toC)) continue;
      lv_obj_move_foreground(t);
      lv_anim_t a;
      lv_anim_init(&a);
      lv_anim_set_var(&a, t);
      lv_anim_set_time(&a, kSlideMs);
      lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
      if (m.fromC != m.toC) {
        lv_anim_set_values(&a, cellPos(m.fromC), cellPos(m.toC));
        lv_anim_set_exec_cb(&a, [](void *o, int32_t v) { lv_obj_set_x(static_cast<lv_obj_t *>(o), (lv_coord_t)v); });
      } else {
        lv_anim_set_values(&a, cellPos(m.fromR), cellPos(m.toR));
        lv_anim_set_exec_cb(&a, [](void *o, int32_t v) { lv_obj_set_y(static_cast<lv_obj_t *>(o), (lv_coord_t)v); });
      }
      lv_anim_start(&a);
    }
    pending_ = res;
    settleTimer_ = lv_timer_create([](lv_timer_t *t) { static_cast<Game2048App *>(t->user_data)->settle(); },
                                   kSlideMs + 10, this);
  }

  // Finish a running slide: rebuild, then check win / game over.
  void settle() {
    if (!settleTimer_) return;
    lv_timer_del(settleTimer_); // safe inside its own callback
    settleTimer_ = nullptr;
    for (int r = 0; r < 4; ++r)
      for (int c = 0; c < 4; ++c)
        if (tiles_[r][c]) lv_anim_del(tiles_[r][c], nullptr);
    rebuild(true, &pending_);
    if (!won_ && game_.hasValue(2048)) {
      won_ = true;
      AudioService::playSequence(SoundId::Success);
      Ui::info("You made 2048!", "Keep swiping for a higher score, or tap " LV_SYMBOL_REFRESH " for a new game.");
    } else if (!game_.canMove()) {
      over_ = true;
      AudioService::playSequence(SoundId::Error);
      save();
      char msg[96];
      snprintf(msg, sizeof(msg), "No moves left. Score %lu. Play again?", (unsigned long)game_.score);
      Ui::confirm("Game over", msg, "New game", [](void *ud) { static_cast<Game2048App *>(ud)->newGame(); }, this);
    }
  }

  void undo() {
    settle();
    if (!undoCount_) return;
    game_ = undo_[--undoCount_];
    over_ = false;
    spawnR_ = -1;
    rebuild(false, nullptr);
  }
};
} // namespace

AppBase *createGame2048App() { return new (std::nothrow) Game2048App(); }
