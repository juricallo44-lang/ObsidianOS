#include "MetroRunApp.h"

#include <math.h>
#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "AppManager.h"
#include "AudioService.h"
#include "HomeBar.h"
#include "Power.h"
#include "Settings.h"
#include "os_logic/metrorun.h"

namespace {
using oslogic::RunInput;
using oslogic::RunObject;
using oslogic::RunObstacle;
using oslogic::RunState;

// ---- camera / projection (screen is 320 x 480 in full-screen mode)
constexpr float kHorizonY = 150.0f;
constexpr float kGroundY = 430.0f; // player's feet at z = 0
constexpr float kDepth = 6.0f;     // perspective constant
constexpr float kLaneW = 92.0f;    // lane spacing at z = 0
constexpr float kViewZ = 70.0f;    // draw distance
constexpr float kFogZ = 40.0f;     // objects fade in beyond this
constexpr int kSleepers = 10;
constexpr float kSleeperGap = 7.0f;
constexpr float kStepMs = 1000.0f / 60.0f;
constexpr int kSwipePx = 28;

inline float persp(float z) { return kDepth / (z + kDepth); }
inline float groundY(float z) { return kHorizonY + (kGroundY - kHorizonY) * persp(z); }
inline float laneX(float lane, float z) { return 160.0f + (lane - 1.0f) * kLaneW * persp(z); }

// fixed game palette: night-time rail yard, independent of the OS theme
const lv_color_t kSkyTop = LV_COLOR_MAKE(0x0B, 0x0E, 0x13);
const lv_color_t kSkyLow = LV_COLOR_MAKE(0x23, 0x2B, 0x36);
const lv_color_t kGround = LV_COLOR_MAKE(0x16, 0x1A, 0x1F);
const lv_color_t kRail = LV_COLOR_MAKE(0x5A, 0x66, 0x74);
const lv_color_t kSleeper = LV_COLOR_MAKE(0x2C, 0x33, 0x3C);
const lv_color_t kTrain = LV_COLOR_MAKE(0xC8, 0x64, 0x2A);
const lv_color_t kTrainEdge = LV_COLOR_MAKE(0xF2, 0xA0, 0x60);
const lv_color_t kLowBar = LV_COLOR_MAKE(0xE8, 0xB0, 0x30);
const lv_color_t kHighBar = LV_COLOR_MAKE(0xE0, 0x48, 0x48);
const lv_color_t kCoin = LV_COLOR_MAKE(0xFF, 0xD0, 0x40);
const lv_color_t kCoinEdge = LV_COLOR_MAKE(0xB8, 0x8A, 0x10);

enum class Look : uint8_t { None, Train, Low, High, Coin };
enum class Phase : uint8_t { Ready, Running, Paused, Over };

lv_obj_t *deco(lv_obj_t *parent) {
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(o, LV_OBJ_FLAG_IGNORE_LAYOUT);
  return o;
}

class MetroRunApp : public AppBase {
public:
  AppId id() const override { return AppId::MetroRun; }
  const char *title() const override { return "Metro Run"; }

  void onCreate(lv_obj_t *root, const Intent &) override {
    best_ = (uint32_t)Settings::getInt("metro", "best", 0);
    AppManager::setFullscreen(true);
    lv_obj_set_style_bg_color(root, kSkyTop, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);

    field_ = lv_obj_create(root);
    lv_obj_remove_style_all(field_);
    lv_obj_set_size(field_, 320, 480);
    lv_obj_clear_flag(field_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(field_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(field_, kSkyTop, 0);
    lv_obj_set_style_bg_grad_color(field_, kSkyLow, 0);
    lv_obj_set_style_bg_grad_dir(field_, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_stop(field_, 0, 0);
    lv_obj_set_style_bg_grad_stop(field_, (uint8_t)(kHorizonY * 255 / 480), 0);
    lv_obj_set_style_bg_opa(field_, LV_OPA_COVER, 0);
    KIT_EVENT(field_, MetroRunApp, onPressed, LV_EVENT_PRESSED);
    KIT_EVENT(field_, MetroRunApp, onPressing, LV_EVENT_PRESSING);
    KIT_EVENT(field_, MetroRunApp, onReleased, LV_EVENT_RELEASED);

    buildScenery();
    buildPool();
    buildHud(root);
    buildCards(root);

    oslogic::runReset(sim_, 1);
    render();
    setPhase(Phase::Ready);
    last_ = lv_tick_get();
    timer_ = lv_timer_create([](lv_timer_t *t) { static_cast<MetroRunApp *>(t->user_data)->tick(); }, 16, this);
  }

  void onResume() override {
    AppManager::setFullscreen(true);
    HomeBar::setVisible(phase_ != Phase::Running, false);
    last_ = lv_tick_get();
    if (timer_) lv_timer_resume(timer_);
  }

  void onPause() override {
    if (phase_ == Phase::Running) setPhase(Phase::Paused);
    if (timer_) lv_timer_pause(timer_);
    setAwake(false);
  }

  void onDestroy() override {
    if (timer_) lv_timer_del(timer_);
    timer_ = nullptr;
    setAwake(false); // the shell restores the chrome once the app is gone
  }

  bool onBack() override {
    if (phase_ == Phase::Running) {
      setPhase(Phase::Paused);
      return true;
    }
    return false;
  }

private:
  // ------------------------------------------------------------ build
  void buildScenery() {
    // ground plane below the horizon
    lv_obj_t *g = deco(field_);
    lv_obj_set_pos(g, 0, (lv_coord_t)kHorizonY);
    lv_obj_set_size(g, 320, (lv_coord_t)(480 - kHorizonY));
    lv_obj_set_style_bg_color(g, kGround, 0);
    lv_obj_set_style_bg_opa(g, LV_OPA_COVER, 0);

    // skyline silhouettes (static, original shapes)
    static const int16_t kTowers[][3] = {{0, 26, 34},   {30, 22, 58},  {56, 30, 40},  {90, 18, 72},  {112, 28, 46},
                                         {146, 20, 30}, {170, 24, 64}, {198, 30, 38}, {232, 18, 52}, {254, 34, 44},
                                         {292, 28, 60}};
    for (auto &t : kTowers) {
      lv_obj_t *b = deco(field_);
      lv_obj_set_pos(b, t[0], (lv_coord_t)(kHorizonY - t[2]));
      lv_obj_set_size(b, t[1], t[2]);
      lv_obj_set_style_bg_color(b, LV_COLOR_MAKE(0x1A, 0x21, 0x2A), 0);
      lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    }

    // sleepers (move toward the camera to show speed)
    for (int i = 0; i < kSleepers; ++i) {
      sleepers_[i] = deco(field_);
      lv_obj_set_style_bg_color(sleepers_[i], kSleeper, 0);
      lv_obj_set_style_bg_opa(sleepers_[i], LV_OPA_COVER, 0);
    }

    // four rails converging towards the vanishing point
    for (int i = 0; i < 4; ++i) {
      float off = (i - 1.5f) * kLaneW;
      railPts_[i][0].x = (lv_coord_t)(160 + off * persp(-1.0f));
      railPts_[i][0].y = (lv_coord_t)groundY(-1.0f);
      railPts_[i][1].x = (lv_coord_t)(160 + off * persp(kViewZ));
      railPts_[i][1].y = (lv_coord_t)groundY(kViewZ);
      lv_obj_t *l = lv_line_create(field_);
      lv_line_set_points(l, railPts_[i], 2);
      lv_obj_set_style_line_color(l, kRail, 0);
      lv_obj_set_style_line_width(l, 2, 0);
      lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_add_flag(l, LV_OBJ_FLAG_IGNORE_LAYOUT);
    }
  }

  void buildPool() {
    layer_ = deco(field_);
    lv_obj_set_size(layer_, 320, 480);
    for (int i = 0; i < RunState::kMaxObjects; ++i) {
      pool_[i] = deco(layer_);
      lv_obj_add_flag(pool_[i], LV_OBJ_FLAG_HIDDEN);
      look_[i] = Look::None;
    }
    shadow_ = deco(field_);
    lv_obj_set_size(shadow_, 40, 10);
    lv_obj_set_style_radius(shadow_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(shadow_, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(shadow_, LV_OPA_50, 0);

    player_ = deco(field_);
    lv_obj_set_style_radius(player_, 10, 0);
    lv_obj_set_style_bg_color(player_, Theme::pal().accent, 0);
    lv_obj_set_style_bg_opa(player_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(player_, lv_color_white(), 0);
    lv_obj_set_style_border_width(player_, 2, 0);
    visor_ = deco(player_);
    lv_obj_set_style_radius(visor_, 3, 0);
    lv_obj_set_style_bg_color(visor_, LV_COLOR_MAKE(0x20, 0x24, 0x2A), 0);
    lv_obj_set_style_bg_opa(visor_, LV_OPA_COVER, 0);
  }

  void buildHud(lv_obj_t *root) {
    scoreLbl_ = Ui::label(root, "0");
    lv_obj_set_style_text_font(scoreLbl_, Theme::font28(), 0);
    lv_obj_set_style_text_color(scoreLbl_, lv_color_white(), 0);
    lv_obj_set_pos(scoreLbl_, 14, 12);
    coinLbl_ = Ui::label(root, "");
    lv_obj_set_style_text_color(coinLbl_, kCoin, 0);
    lv_obj_set_pos(coinLbl_, 14, 48);
    bestLbl_ = Ui::label(root, "");
    lv_obj_set_style_text_color(bestLbl_, LV_COLOR_MAKE(0xA0, 0xA8, 0xB4), 0);
    lv_obj_set_style_text_font(bestLbl_, Theme::font12(), 0);
    lv_obj_set_pos(bestLbl_, 14, 70);
    pauseBtn_ = Ui::iconButton(root, LV_SYMBOL_PAUSE,
                               [](void *ud) {
                                 MetroRunApp *self = static_cast<MetroRunApp *>(ud);
                                 if (self->phase_ == Phase::Running) self->setPhase(Phase::Paused);
                               },
                               this, 44);
    lv_obj_align(pauseBtn_, LV_ALIGN_TOP_RIGHT, -10, 10);
  }

  lv_obj_t *card(lv_obj_t *root, const char *title, lv_obj_t **text) {
    lv_obj_t *c = lv_obj_create(root);
    lv_obj_remove_style_all(c);
    lv_obj_add_style(c, Theme::card(), 0);
    lv_obj_set_width(c, 280);
    lv_obj_set_height(c, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(c, 10, 0);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(c, LV_ALIGN_CENTER, 0, 0);
    Ui::label(c, title, Theme::big());
    *text = Ui::labelWrap(c, "");
    lv_obj_set_style_text_align(*text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
    return c;
  }

  lv_obj_t *cardRow(lv_obj_t *c) {
    lv_obj_t *r = Ui::row(c, 8);
    lv_obj_set_width(r, lv_pct(100));
    return r;
  }

  void cardBtn(lv_obj_t *row, const char *text, bool accent, Ui::Cb cb) {
    lv_obj_t *b = Ui::button(row, text, accent, cb, this);
    lv_obj_set_flex_grow(b, 1);
  }

  void buildCards(lv_obj_t *root) {
    readyCard_ = card(root, "Metro Run", &readyText_);
    lv_obj_t *r = cardRow(readyCard_);
    cardBtn(r, "Exit", false, [](void *) { AppManager::back(); });
    cardBtn(r, LV_SYMBOL_PLAY " Run", true, [](void *ud) { static_cast<MetroRunApp *>(ud)->newGame(); });

    pauseCard_ = card(root, "Paused", &pauseText_);
    r = cardRow(pauseCard_);
    cardBtn(r, "Exit", false, [](void *) { AppManager::back(); });
    cardBtn(r, LV_SYMBOL_PLAY " Resume", true,
            [](void *ud) { static_cast<MetroRunApp *>(ud)->setPhase(Phase::Running); });

    overCard_ = card(root, "Game over", &overText_);
    r = cardRow(overCard_);
    cardBtn(r, "Exit", false, [](void *) { AppManager::back(); });
    cardBtn(r, LV_SYMBOL_REFRESH " Retry", true, [](void *ud) { static_cast<MetroRunApp *>(ud)->newGame(); });
  }

  // ------------------------------------------------------------ state
  void setAwake(bool on) {
    if (on == awake_) return;
    awake_ = on;
    Power::keepAwake(on);
  }

  void setPhase(Phase p) {
    phase_ = p;
    lv_obj_add_flag(readyCard_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(pauseCard_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(overCard_, LV_OBJ_FLAG_HIDDEN);
    bool running = p == Phase::Running;
    HomeBar::setVisible(!running, false); // swipes near the bottom belong to the game while running
    setAwake(running);
    if (running) {
      lv_obj_clear_flag(pauseBtn_, LV_OBJ_FLAG_HIDDEN);
      last_ = lv_tick_get();
      acc_ = 0;
      return;
    }
    lv_obj_add_flag(pauseBtn_, LV_OBJ_FLAG_HIDDEN);
    switch (p) {
    case Phase::Ready:
      lv_label_set_text_fmt(readyText_,
                            "Swipe left / right to change track, up to jump low barriers, down to slide under "
                            "high ones. Trains block a whole track.\n\nBest: %lu",
                            (unsigned long)best_);
      lv_obj_clear_flag(readyCard_, LV_OBJ_FLAG_HIDDEN);
      break;
    case Phase::Paused:
      lv_label_set_text_fmt(pauseText_, "Score %lu  \xE2\x80\xA2  %lu coins", (unsigned long)oslogic::runScore(sim_),
                            (unsigned long)sim_.coins);
      lv_obj_clear_flag(pauseCard_, LV_OBJ_FLAG_HIDDEN);
      break;
    default: {
      uint32_t score = oslogic::runScore(sim_);
      bool record = score > best_;
      if (record) {
        best_ = score;
        Settings::setInt("metro", "best", (int32_t)best_);
      }
      lv_label_set_text_fmt(overText_, "%s%lu points\n%lu m  \xE2\x80\xA2  %lu coins\nBest: %lu",
                            record ? "New best! " : "", (unsigned long)score, (unsigned long)sim_.distance,
                            (unsigned long)sim_.coins, (unsigned long)best_);
      lv_obj_clear_flag(overCard_, LV_OBJ_FLAG_HIDDEN);
      break;
    }
    }
  }

  void newGame() {
    oslogic::runReset(sim_, Kit::randBelow(0xFFFFFFFEu) + 1u);
    input_ = RunInput::None;
    lastCoins_ = 0;
    lv_obj_set_style_bg_color(player_, Theme::pal().accent, 0);
    render();
    setPhase(Phase::Running);
  }

  // ------------------------------------------------------------ loop
  void tick() {
    uint32_t now = lv_tick_get();
    float el = (float)(now - last_);
    last_ = now;
    if (phase_ != Phase::Running) return;
    acc_ += el;
    if (acc_ > 100.0f) acc_ = 100.0f; // never spiral after a stall
    bool stepped = false;
    while (acc_ >= kStepMs && !sim_.dead) {
      oslogic::runStep(sim_, input_);
      input_ = RunInput::None;
      acc_ -= kStepMs;
      stepped = true;
    }
    if (!stepped) return;
    if (sim_.coins != lastCoins_) {
      lastCoins_ = sim_.coins;
      AudioService::playTone(1568, 40, 60, true);
    }
    render();
    if (sim_.dead) {
      AudioService::playTone(196, 260, 80, true);
      lv_obj_set_style_bg_color(player_, LV_COLOR_MAKE(0xE0, 0x40, 0x40), 0);
      setPhase(Phase::Over);
    }
  }

  // ------------------------------------------------------------ render
  void render() {
    // sleepers scroll with the distance travelled
    float phase = fmodf(sim_.distance, kSleeperGap);
    for (int i = 0; i < kSleepers; ++i) {
      float z = i * kSleeperGap - phase;
      if (z < -1.0f || z > kViewZ) {
        lv_obj_add_flag(sleepers_[i], LV_OBJ_FLAG_HIDDEN);
        continue;
      }
      float s = persp(z);
      lv_coord_t w = (lv_coord_t)(kLaneW * 3.2f * s), h = (lv_coord_t)(8 * s + 1);
      lv_obj_set_pos(sleepers_[i], (lv_coord_t)(160 - w / 2), (lv_coord_t)(groundY(z) - h / 2));
      lv_obj_set_size(sleepers_[i], w, h);
      lv_obj_clear_flag(sleepers_[i], LV_OBJ_FLAG_HIDDEN);
    }

    // obstacles and coins, far to near
    int order[RunState::kMaxObjects];
    float key[RunState::kMaxObjects];
    int n = 0;
    for (int i = 0; i < RunState::kMaxObjects; ++i) {
      const RunObject &o = sim_.objs[i];
      bool train = !o.coin && o.type == RunObstacle::Train;
      bool show = o.active && o.z < kViewZ && (train ? o.z + o.len > 0.5f : o.z > -0.5f);
      if (!show) {
        lv_obj_add_flag(pool_[i], LV_OBJ_FLAG_HIDDEN);
        continue;
      }
      float z = o.z < 0.3f ? 0.3f : o.z;
      place(i, o, z);
      // insertion sort by depth (far first)
      int k = n++;
      while (k > 0 && key[k - 1] < z) {
        key[k] = key[k - 1];
        order[k] = order[k - 1];
        --k;
      }
      key[k] = z;
      order[k] = i;
    }
    for (int k = 0; k < n; ++k)
      if ((int)lv_obj_get_index(pool_[order[k]]) != k) lv_obj_move_to_index(pool_[order[k]], k);

    // player
    bool slide = oslogic::runSliding(sim_);
    float lift = 0;
    if (oslogic::runAirborne(sim_)) {
      float t = 1.0f - sim_.jumpT / oslogic::kRunJumpTime;
      lift = sinf(t * (float)M_PI) * 80.0f;
    }
    lv_coord_t pw = slide ? 46 : 36, ph = slide ? 26 : 58;
    float px = laneX(sim_.laneX, 0);
    lv_obj_set_size(player_, pw, ph);
    lv_obj_set_pos(player_, (lv_coord_t)(px - pw / 2.0f), (lv_coord_t)(kGroundY - ph - lift));
    lv_obj_set_size(visor_, pw - 12, 8);
    lv_obj_set_pos(visor_, 4, 6);
    lv_coord_t sw = (lv_coord_t)(40 - lift / 4);
    lv_obj_set_size(shadow_, sw, 10);
    lv_obj_set_pos(shadow_, (lv_coord_t)(px - sw / 2.0f), (lv_coord_t)(kGroundY - 5));

    // HUD
    lv_label_set_text_fmt(scoreLbl_, "%lu", (unsigned long)oslogic::runScore(sim_));
    lv_label_set_text_fmt(coinLbl_, LV_SYMBOL_PLUS " %lu coins", (unsigned long)sim_.coins);
    lv_label_set_text_fmt(bestLbl_, "Best %lu", (unsigned long)best_);
  }

  void restyle(int i, Look look) {
    if (look_[i] == look) return;
    look_[i] = look;
    lv_obj_t *o = pool_[i];
    lv_obj_set_style_border_side(o, LV_BORDER_SIDE_FULL, 0);
    switch (look) {
    case Look::Train:
      lv_obj_set_style_radius(o, 8, 0);
      lv_obj_set_style_bg_color(o, kTrain, 0);
      lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
      lv_obj_set_style_border_color(o, kTrainEdge, 0);
      break;
    case Look::Low:
      lv_obj_set_style_radius(o, 2, 0);
      lv_obj_set_style_bg_color(o, kLowBar, 0);
      lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
      lv_obj_set_style_border_color(o, lv_color_black(), 0);
      break;
    case Look::High: // a gate: posts and a top bar, open underneath
      lv_obj_set_style_radius(o, 2, 0);
      lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
      lv_obj_set_style_border_color(o, kHighBar, 0);
      lv_obj_set_style_border_side(o, (lv_border_side_t)(LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_RIGHT),
                                   0);
      break;
    case Look::Coin:
      lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
      lv_obj_set_style_bg_color(o, kCoin, 0);
      lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
      lv_obj_set_style_border_color(o, kCoinEdge, 0);
      break;
    default: break;
    }
  }

  void place(int i, const RunObject &ob, float z) {
    lv_obj_t *o = pool_[i];
    float s = persp(z);
    float x = laneX(ob.lane, z), gy = groundY(z);
    float w, h, top;
    if (ob.coin) {
      restyle(i, Look::Coin);
      w = h = 22 * s + 2;
      top = gy - (26 + ob.height * 50) * s - h / 2;
      lv_obj_set_style_border_width(o, (lv_coord_t)(3 * s + 1), 0);
    } else if (ob.type == RunObstacle::Train) {
      restyle(i, Look::Train);
      w = 80 * s;
      h = 120 * s;
      top = gy - h;
      lv_obj_set_style_border_width(o, (lv_coord_t)(4 * s + 1), 0);
    } else if (ob.type == RunObstacle::LowBarrier) {
      restyle(i, Look::Low);
      w = 84 * s;
      h = 26 * s + 2;
      top = gy - h;
      lv_obj_set_style_border_width(o, (lv_coord_t)(2 * s + 1), 0);
    } else {
      restyle(i, Look::High);
      w = 84 * s;
      h = 96 * s + 2;
      top = gy - h;
      lv_obj_set_style_border_width(o, (lv_coord_t)(9 * s + 2), 0);
    }
    lv_obj_set_pos(o, (lv_coord_t)(x - w / 2), (lv_coord_t)top);
    lv_obj_set_size(o, (lv_coord_t)(w < 2 ? 2 : w), (lv_coord_t)(h < 2 ? 2 : h));
    lv_opa_t opa = z <= kFogZ ? (lv_opa_t)LV_OPA_COVER : (lv_opa_t)(255 * (kViewZ - z) / (kViewZ - kFogZ));
    lv_obj_set_style_opa(o, opa, 0);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
  }

  // ------------------------------------------------------------ input
  void onPressed(lv_event_t *) {
    lv_indev_t *in = lv_indev_get_act();
    if (in) lv_indev_get_point(in, &pressPt_);
    swiped_ = false;
  }

  void onPressing(lv_event_t *) {
    if (swiped_ || phase_ != Phase::Running) return;
    lv_indev_t *in = lv_indev_get_act();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    int dx = p.x - pressPt_.x, dy = p.y - pressPt_.y;
    if (abs(dx) < kSwipePx && abs(dy) < kSwipePx) return;
    swiped_ = true;
    if (abs(dx) > abs(dy))
      input_ = dx > 0 ? RunInput::Right : RunInput::Left;
    else
      input_ = dy < 0 ? RunInput::Jump : RunInput::Slide;
  }

  void onReleased(lv_event_t *) {
    // a plain tap on the field starts a run from the title card
    if (!swiped_ && phase_ == Phase::Ready) newGame();
  }

  // state
  RunState sim_;
  Phase phase_ = Phase::Ready;
  RunInput input_ = RunInput::None;
  uint32_t best_ = 0, lastCoins_ = 0;
  uint32_t last_ = 0;
  float acc_ = 0;
  bool awake_ = false;
  bool swiped_ = false;
  lv_point_t pressPt_{0, 0};

  // widgets
  lv_timer_t *timer_ = nullptr;
  lv_obj_t *field_ = nullptr, *layer_ = nullptr;
  lv_obj_t *sleepers_[kSleepers] = {};
  lv_point_t railPts_[4][2];
  lv_obj_t *pool_[RunState::kMaxObjects] = {};
  Look look_[RunState::kMaxObjects];
  lv_obj_t *player_ = nullptr, *visor_ = nullptr, *shadow_ = nullptr;
  lv_obj_t *scoreLbl_ = nullptr, *coinLbl_ = nullptr, *bestLbl_ = nullptr, *pauseBtn_ = nullptr;
  lv_obj_t *readyCard_ = nullptr, *readyText_ = nullptr;
  lv_obj_t *pauseCard_ = nullptr, *pauseText_ = nullptr;
  lv_obj_t *overCard_ = nullptr, *overText_ = nullptr;
};
} // namespace

AppBase *createMetroRunApp() { return new (std::nothrow) MetroRunApp(); }
