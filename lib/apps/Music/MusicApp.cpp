#include "MusicApp.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <math.h>
#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "AppManager.h"
#include "AudioService.h"
#include "Settings.h"
#include "Storage.h"
#include "TimeService.h"
#include "Toast.h"

namespace {
constexpr int kMaxTracks = 64;
constexpr int kSteps = 16;
constexpr int kVoices = 4;
constexpr int kMaxRecs = 40;
const char *const kTabNames[3] = {"Library", "Chiptune", "Recorder"};
const char *const kMusicDirs[2] = {FS_ROOT "/music", SD_ROOT "/music"};
const char *const kNoteOpts = "C4\nD4\nE4\nG4\nA4\nC5\nD5\nE5\nG5\nA5";
const uint8_t kNotes[10] = {60, 62, 64, 67, 69, 72, 74, 76, 79, 81};
const char *const kRepeatText[3] = {LV_SYMBOL_LOOP " Off", LV_SYMBOL_LOOP " All", LV_SYMBOL_LOOP " One"};

void fmtTime(uint32_t ms, char *out, size_t cap) {
  uint32_t s = ms / 1000;
  snprintf(out, cap, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

const char *recDir() { return Storage::sdMounted() ? SD_ROOT "/recordings" : FS_ROOT "/recordings"; }

// ---------------------------------------------------------------- background player
// Lives outside the app so a playlist keeps advancing after Music is closed.
struct Player {
  bool active = false;   // the playlist drives the audio engine
  bool waiting = false;  // a play command is in flight
  uint32_t waitMs = 0;
  int count = 0;
  int cur = 0;
  int repeat = 0;        // 0 off, 1 all, 2 one
  bool shuffle = false;
  char (*paths)[160] = nullptr;
  lv_timer_t *timer = nullptr;
};
Player s_pl;

void playerPlay(int idx) {
  if (idx < 0 || idx >= s_pl.count) return;
  s_pl.cur = idx;
  s_pl.active = true;
  s_pl.waiting = true;
  s_pl.waitMs = millis();
  AudioService::playWav(s_pl.paths[idx]);
}

void playerStep(int dir, bool automatic) {
  if (s_pl.count == 0) return;
  if (automatic && s_pl.repeat == 2) {
    playerPlay(s_pl.cur);
    return;
  }
  int n;
  if (s_pl.shuffle && s_pl.count > 1) {
    n = (int)Kit::randBelow((uint32_t)s_pl.count - 1);
    if (n >= s_pl.cur) ++n;
  } else {
    n = s_pl.cur + dir;
    if (n < 0) n = s_pl.repeat == 1 || !automatic ? s_pl.count - 1 : 0;
    if (n >= s_pl.count) {
      if (s_pl.repeat == 1 || !automatic) n = 0;
      else {
        s_pl.active = false; // end of the playlist
        return;
      }
    }
  }
  playerPlay(n);
}

void playerTick(lv_timer_t *) {
  if (!s_pl.active) return;
  AudioPlayState st = AudioService::state();
  if (s_pl.waiting) {
    if (st == AudioPlayState::Playing || st == AudioPlayState::Paused || millis() - s_pl.waitMs > 3000) s_pl.waiting = false;
    if (st == AudioPlayState::Error) {
      s_pl.waiting = false;
      s_pl.active = false;
    }
    return;
  }
  if (st == AudioPlayState::Finished) playerStep(1, true);
  else if (st == AudioPlayState::Error || !AudioService::mainActive()) s_pl.active = false;
}

bool playerInit() {
  if (!s_pl.paths) s_pl.paths = static_cast<char (*)[160]>(heap_caps_calloc(kMaxTracks, 160, MALLOC_CAP_SPIRAM));
  if (!s_pl.paths) return false;
  if (!s_pl.timer) s_pl.timer = lv_timer_create(playerTick, 300, nullptr);
  return true;
}

struct Track {
  char path[160];
  char name[64];
  uint32_t durMs;
  uint32_t rate;
  uint8_t ch;
  uint8_t bits;
  bool valid;
};

class MusicApp : public AppBase {
public:
  ~MusicApp() override {
    if (tracks_) heap_caps_free(tracks_);
    if (recs_) heap_caps_free(recs_);
  }
  AppId id() const override { return AppId::Music; }
  const char *title() const override { return "Music"; }

  void onCreate(lv_obj_t *root, const Intent &in) override {
    tracks_ = static_cast<Track *>(heap_caps_calloc(kMaxTracks, sizeof(Track), MALLOC_CAP_SPIRAM));
    recs_ = static_cast<DirEntry *>(heap_caps_calloc(kMaxRecs, sizeof(DirEntry), MALLOC_CAP_SPIRAM));
    loadPattern();
    Ui::header(root, "Music");
    lv_obj_t *body = Ui::body(root);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_bottom(body, 4, 0);
    tab_ = Settings::getInt("music", "tab", 0);
    if (tab_ < 0 || tab_ > 2) tab_ = 0;
    tabs_ = Ui::tabs(
        body, kTabNames, 3, tab_,
        [](void *ud, int i) {
          auto *self = static_cast<MusicApp *>(ud);
          if (i == self->tab_) return;
          self->tab_ = i;
          Settings::setInt("music", "tab", i);
          self->showTab();
        },
        this);
    lv_obj_set_width(tabs_, lv_pct(100));
    page_ = Ui::plain(body);
    lv_obj_set_width(page_, lv_pct(100));
    lv_obj_set_flex_grow(page_, 1);
    lv_obj_set_flex_flow(page_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(page_, 6, 0);
    ui_ = lv_timer_create([](lv_timer_t *t) { static_cast<MusicApp *>(t->user_data)->tick(); }, 150, this);
    showTab();
    handleIntent(in);
  }

  void onIntent(const Intent &in) override { handleIntent(in); }

  void onPause() override {
    if (ui_) lv_timer_pause(ui_);
    AudioService::micMonitor(false);
  }
  void onResume() override {
    if (ui_) lv_timer_resume(ui_);
    if (tab_ == 2) {
      AudioService::micMonitor(true);
      fillRecordings();
    }
  }

  void onDestroy() override {
    if (ui_) lv_timer_del(ui_);
    ui_ = nullptr;
    AudioService::micMonitor(false);
    if (AudioService::state() == AudioPlayState::Recording) AudioService::stopRecord();
    lv_async_call_cancel(asyncRecs, this);
  }

private:
  struct Ctx {
    MusicApp *app;
    int idx;
  };

  lv_obj_t *tabs_ = nullptr;
  lv_obj_t *page_ = nullptr;
  lv_timer_t *ui_ = nullptr;
  int tab_ = 0;

  // library
  Track *tracks_ = nullptr;
  int nTracks_ = 0;
  Ctx tctx_[kMaxTracks] = {};
  lv_obj_t *npTitle_ = nullptr;
  lv_obj_t *npTime_ = nullptr;
  lv_obj_t *npSeek_ = nullptr;
  lv_obj_t *npLevel_ = nullptr;
  lv_obj_t *playBtn_ = nullptr;
  lv_obj_t *repeatBtn_ = nullptr;
  lv_obj_t *shuffleBtn_ = nullptr;
  bool seeking_ = false;

  // chiptune
  ChipPattern pat_{};
  lv_obj_t *cells_[kVoices][kSteps] = {};
  Ctx cellCtx_[kVoices * kSteps] = {};
  Ctx songCtx_[16] = {};
  int noteIdx_ = 5;
  int8_t lastStep_ = -1;
  lv_obj_t *patBtn_ = nullptr;

  // recorder
  DirEntry *recs_ = nullptr;
  int nRecs_ = 0;
  Ctx rctx_[kMaxRecs] = {};
  lv_obj_t *recBtn_ = nullptr;
  lv_obj_t *recLevel_ = nullptr;
  lv_obj_t *recTime_ = nullptr;
  lv_obj_t *recList_ = nullptr;
  int menuIdx_ = -1;

  static void asyncRecs(void *ud) { static_cast<MusicApp *>(ud)->fillRecordings(); }

  void handleIntent(const Intent &in) {
    if (!intentIs(in, "open_path") || !in.str[0]) return;
    AudioService::WavInfo wi;
    if (!AudioService::probeWav(in.str, wi)) {
      Toast::show(ToastKind::Error, "Only PCM WAV (8/16-bit, mono/stereo, 8-48 kHz) can be played");
      return;
    }
    if (tab_ != 0) {
      tab_ = 0;
      Ui::tabsSelect(tabs_, 0);
      showTab();
    }
    for (int i = 0; i < nTracks_; ++i)
      if (!strcmp(tracks_[i].path, in.str)) {
        playFromLibrary(i);
        return;
      }
    if (!playerInit()) return;
    strlcpy(s_pl.paths[0], in.str, 160);
    s_pl.count = 1;
    playerPlay(0);
  }

  void showTab() {
    AudioService::micMonitor(tab_ == 2);
    lv_obj_clean(page_);
    npTitle_ = npTime_ = npSeek_ = npLevel_ = playBtn_ = repeatBtn_ = shuffleBtn_ = nullptr;
    recBtn_ = recLevel_ = recTime_ = recList_ = patBtn_ = nullptr;
    memset(cells_, 0, sizeof(cells_));
    lastStep_ = -1;
    if (tab_ == 0) buildLibrary();
    else if (tab_ == 1) buildChiptune();
    else buildRecorder();
  }

  // ------------------------------------------------------------ library
  void scanLibrary() {
    nTracks_ = 0;
    if (!tracks_) return;
    DirEntry *e = static_cast<DirEntry *>(heap_caps_malloc(sizeof(DirEntry) * kMaxTracks, MALLOC_CAP_SPIRAM));
    if (!e) return;
    for (int d = 0; d < 2; ++d) {
      if (d == 1 && !Storage::sdMounted()) continue;
      int n = Storage::listDir(kMusicDirs[d], e, kMaxTracks);
      for (int i = 0; i < n && nTracks_ < kMaxTracks; ++i) {
        if (e[i].isDir || !Storage::hasExt(e[i].name, "wav")) continue;
        Track &t = tracks_[nTracks_++];
        Storage::joinPath(t.path, sizeof(t.path), kMusicDirs[d], e[i].name);
        strlcpy(t.name, e[i].name, sizeof(t.name));
        char *dot = strrchr(t.name, '.');
        if (dot) *dot = 0;
        AudioService::WavInfo wi;
        t.valid = AudioService::probeWav(t.path, wi);
        if (t.valid) {
          t.rate = wi.rate;
          t.ch = (uint8_t)wi.channels;
          t.bits = (uint8_t)wi.bits;
          uint32_t bps = wi.rate * wi.channels * (wi.bits / 8);
          t.durMs = bps ? (uint32_t)((uint64_t)wi.dataBytes * 1000 / bps) : 0;
        }
      }
    }
    heap_caps_free(e);
  }

  void buildLibrary() {
    scanLibrary();
    lv_obj_t *card = Ui::card(page_);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, 6, 0);
    npTitle_ = Ui::label(card, "Nothing playing", Theme::text());
    lv_label_set_long_mode(npTitle_, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(npTitle_, lv_pct(100));
    lv_obj_t *r = Ui::row(card, 8);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    npLevel_ = Ui::progressBar(r, 60, 8);
    lv_bar_set_range(npLevel_, 0, 100);
    npTime_ = Ui::label(r, "0:00 / 0:00", Theme::small());
    npSeek_ = lv_slider_create(card);
    lv_obj_set_width(npSeek_, lv_pct(96));
    lv_slider_set_range(npSeek_, 0, 100);
    lv_obj_set_style_bg_color(npSeek_, Theme::pal().accent, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(npSeek_, Theme::pal().accent, LV_PART_KNOB);
    KIT_EVENT(npSeek_, MusicApp, onSeek, LV_EVENT_ALL);
    lv_obj_t *c = Ui::row(card, 6);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    shuffleBtn_ = Ui::iconButton(c, LV_SYMBOL_SHUFFLE, [](void *ud) { static_cast<MusicApp *>(ud)->toggleShuffle(); }, this, 40);
    Ui::iconButton(c, LV_SYMBOL_PREV, [](void *) { playerStep(-1, false); }, nullptr, 40);
    playBtn_ = Ui::iconButton(c, LV_SYMBOL_PLAY, [](void *ud) { static_cast<MusicApp *>(ud)->playPause(); }, this, 48);
    Ui::styleAsAccent(playBtn_, true);
    Ui::iconButton(c, LV_SYMBOL_NEXT, [](void *) { playerStep(1, false); }, nullptr, 40);
    repeatBtn_ = Ui::button(c, kRepeatText[s_pl.repeat], false, [](void *ud) { static_cast<MusicApp *>(ud)->cycleRepeat(); }, this);
    Ui::styleAsAccent(shuffleBtn_, s_pl.shuffle);
    Ui::styleAsAccent(repeatBtn_, s_pl.repeat != 0);
    lv_obj_t *vol = Ui::sliderRow(card, LV_SYMBOL_VOLUME_MAX, 0, 100, AudioService::volume(),
                                  [](void *, int v) {
                                    AudioService::setVolume((uint8_t)v);
                                    Settings::update([v](SysSettings &s) { s.vol = (uint8_t)v; });
                                  },
                                  nullptr);
    lv_obj_set_width(vol, lv_pct(100));

    lv_obj_t *list = Ui::column(page_, 4);
    lv_obj_set_width(list, lv_pct(100));
    lv_obj_set_flex_grow(list, 1);
    lv_obj_set_style_pad_all(list, 0, 0);
    if (nTracks_ == 0) {
      Ui::emptyState(list, IconId::Music, "No WAV files. Copy PCM .wav files to /music on the SD card or internal storage.");
      return;
    }
    for (int i = 0; i < nTracks_; ++i) {
      const Track &t = tracks_[i];
      char sub[64], dur[12];
      if (t.valid) {
        fmtTime(t.durMs, dur, sizeof(dur));
        snprintf(sub, sizeof(sub), "%s  \xE2\x80\xA2  %lu Hz  \xE2\x80\xA2  %u-bit %s", dur, (unsigned long)t.rate, t.bits,
                 t.ch == 2 ? "stereo" : "mono");
      } else {
        strlcpy(sub, "Unsupported WAV format", sizeof(sub));
      }
      Ui::RowOpts o;
      o.symbol = LV_SYMBOL_AUDIO;
      o.subtitle = sub;
      tctx_[i] = Ctx{this, i};
      Ui::listRow(list, t.name, o,
                  [](void *ud) {
                    auto *cx = static_cast<Ctx *>(ud);
                    cx->app->playFromLibrary(cx->idx);
                  },
                  &tctx_[i]);
    }
  }

  void playFromLibrary(int idx) {
    if (idx < 0 || idx >= nTracks_) return;
    if (!tracks_[idx].valid) {
      Toast::show(ToastKind::Error, "This WAV format is not supported");
      return;
    }
    if (!playerInit()) return;
    int n = 0, start = 0;
    for (int i = 0; i < nTracks_; ++i) {
      if (!tracks_[i].valid) continue;
      if (i == idx) start = n;
      strlcpy(s_pl.paths[n++], tracks_[i].path, 160);
    }
    s_pl.count = n;
    playerPlay(start);
  }

  void playPause() {
    AudioPlayState st = AudioService::state();
    if (st == AudioPlayState::Playing && AudioService::mainActive()) AudioService::pause();
    else if (st == AudioPlayState::Paused) AudioService::resume();
    else if (s_pl.count) playerPlay(s_pl.cur);
    else if (nTracks_) playFromLibrary(0);
    else Toast::show(ToastKind::Info, "No tracks to play");
  }

  void toggleShuffle() {
    s_pl.shuffle = !s_pl.shuffle;
    Ui::styleAsAccent(shuffleBtn_, s_pl.shuffle);
  }

  void cycleRepeat() {
    s_pl.repeat = (s_pl.repeat + 1) % 3;
    Ui::setButtonText(repeatBtn_, kRepeatText[s_pl.repeat]);
    Ui::styleAsAccent(repeatBtn_, s_pl.repeat != 0);
  }

  void onSeek(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) seeking_ = true;
    else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
      seeking_ = false;
      if (AudioService::mainActive()) AudioService::seekPct((uint8_t)lv_slider_get_value(npSeek_));
    }
  }

  void tickLibrary() {
    if (!npTitle_) return;
    bool ours = s_pl.active && s_pl.count;
    const char *name = ours ? Storage::baseName(s_pl.paths[s_pl.cur]) : "Nothing playing";
    if (strcmp(lv_label_get_text(npTitle_), name)) lv_label_set_text(npTitle_, name);
    uint32_t pos = AudioService::positionMs(), dur = AudioService::durationMs();
    char a[12], b[12], t[32];
    fmtTime(ours ? pos : 0, a, sizeof(a));
    fmtTime(ours ? dur : 0, b, sizeof(b));
    snprintf(t, sizeof(t), "%s / %s", a, b);
    lv_label_set_text(npTime_, t);
    if (!seeking_) lv_slider_set_value(npSeek_, ours && dur ? (int32_t)((uint64_t)pos * 100 / dur) : 0, LV_ANIM_OFF);
    lv_bar_set_value(npLevel_, AudioService::outputLevel(), LV_ANIM_ON);
    bool playing = AudioService::state() == AudioPlayState::Playing && AudioService::mainActive();
    Ui::setButtonText(playBtn_, playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
  }

  // ------------------------------------------------------------ chiptune
  void loadPattern() {
    if (Settings::getBlob("music", "pat", &pat_, sizeof(pat_)) == sizeof(pat_) && pat_.bpm >= 60) return;
    pat_ = ChipPattern{};
    pat_.bpm = 120;
    static const uint8_t lead[kSteps] = {72, 0, 76, 0, 79, 0, 76, 0, 74, 0, 72, 0, 69, 0, 72, 0};
    static const uint8_t bass[kSteps] = {48, 0, 0, 0, 55, 0, 0, 0, 53, 0, 0, 0, 55, 0, 0, 0};
    for (int s = 0; s < kSteps; ++s) {
      pat_.notes[0][s] = lead[s];
      pat_.notes[2][s] = bass[s];
      pat_.notes[3][s] = (s % 4 == 2) ? 1 : 0;
    }
  }

  void savePattern() { Settings::setBlob("music", "pat", &pat_, sizeof(pat_)); }

  void buildChiptune() {
    lv_obj_t *scroll = Ui::column(page_, 6);
    lv_obj_set_width(scroll, lv_pct(100));
    lv_obj_set_flex_grow(scroll, 1);
    lv_obj_set_style_pad_all(scroll, 0, 0);
    Ui::sectionTitle(scroll, "Songs");
    int n = AudioService::chiptuneCount();
    if (n > 16) n = 16;
    for (int i = 0; i < n; ++i) {
      songCtx_[i] = Ctx{this, i};
      Ui::RowOpts o;
      o.symbol = LV_SYMBOL_PLAY;
      o.subtitle = "4-voice chiptune (original)";
      Ui::listRow(scroll, AudioService::chiptuneName(i), o,
                  [](void *ud) {
                    auto *c = static_cast<Ctx *>(ud);
                    s_pl.active = false;
                    AudioService::playChiptune((uint8_t)c->idx);
                  },
                  &songCtx_[i]);
    }
    lv_obj_t *stop = Ui::button(scroll, LV_SYMBOL_STOP " Stop", false, [](void *) {
      s_pl.active = false;
      AudioService::stop();
    }, nullptr);
    lv_obj_set_width(stop, lv_pct(100));

    Ui::sectionTitle(scroll, "Sequencer");
    Ui::labelWrap(scroll, "Rows: pulse 1, pulse 2, triangle (bass, one octave down), noise. Pick a note, then tap steps.",
                  Theme::small());
    lv_obj_t *ctl = Ui::row(scroll, 6);
    lv_obj_set_flex_align(ctl, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    Ui::dropdown(ctl, kNoteOpts, noteIdx_, [](void *ud, int i) { static_cast<MusicApp *>(ud)->noteIdx_ = i; }, this);
    lv_obj_t *bpm = Ui::stepper(ctl, 60, 220, 5, pat_.bpm,
                                [](void *ud, int v) {
                                  auto *self = static_cast<MusicApp *>(ud);
                                  self->pat_.bpm = (uint8_t)v;
                                  self->savePattern();
                                  if (AudioService::patternStep() >= 0) AudioService::playPattern(self->pat_, true);
                                },
                                this);
    (void)bpm;
    Ui::label(ctl, "BPM", Theme::small());
    lv_obj_t *grid = Ui::plain(scroll);
    lv_obj_set_size(grid, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_gap(grid, 2, 0);
    for (int v = 0; v < kVoices; ++v) {
      for (int s = 0; s < kSteps; ++s) {
        lv_obj_t *c = lv_obj_create(grid);
        lv_obj_remove_style_all(c);
        lv_obj_set_size(c, 16, 24);
        lv_obj_set_style_radius(c, 3, 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(c, Theme::pal().text, 0);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        cells_[v][s] = c;
        int k = v * kSteps + s;
        cellCtx_[k] = Ctx{this, k};
        lv_obj_add_event_cb(
            c,
            [](lv_event_t *e) {
              auto *cx = static_cast<Ctx *>(lv_event_get_user_data(e));
              cx->app->toggleCell(cx->idx / kSteps, cx->idx % kSteps);
            },
            LV_EVENT_CLICKED, &cellCtx_[k]);
        paintCell(v, s);
      }
    }
    lv_obj_t *r = Ui::row(scroll, 6);
    patBtn_ = Ui::button(r, LV_SYMBOL_PLAY " Play pattern", true, [](void *ud) { static_cast<MusicApp *>(ud)->togglePattern(); }, this);
    lv_obj_set_flex_grow(patBtn_, 1);
    Ui::button(r, "Clear", false,
               [](void *ud) {
                 Ui::confirm("Clear pattern", "Remove every note from the sequencer?", "Clear",
                             [](void *u) {
                               auto *self = static_cast<MusicApp *>(u);
                               memset(self->pat_.notes, 0, sizeof(self->pat_.notes));
                               self->savePattern();
                               for (int v = 0; v < kVoices; ++v)
                                 for (int s = 0; s < kSteps; ++s) self->paintCell(v, s);
                               if (AudioService::patternStep() >= 0) AudioService::playPattern(self->pat_, true);
                             },
                             ud, true);
               },
               this);
  }

  void paintCell(int v, int s) {
    lv_obj_t *c = cells_[v][s];
    if (!c) return;
    uint8_t n = pat_.notes[v][s];
    lv_color_t col;
    if (!n) col = s % 4 == 0 ? Theme::pal().pressed : Theme::pal().tile;
    else if (v == 3) col = Theme::pal().text;
    else col = lv_color_hsv_to_rgb((uint16_t)((n % 12) * 30), 75, 95);
    lv_obj_set_style_bg_color(c, col, 0);
  }

  void toggleCell(int v, int s) {
    uint8_t note = v == 3 ? 1 : (uint8_t)(kNotes[noteIdx_] - (v == 2 ? 12 : 0));
    pat_.notes[v][s] = pat_.notes[v][s] == note ? 0 : note;
    if (pat_.notes[v][s] && v != 3) AudioService::playTone((uint16_t)(440.0f * powf(2.0f, (note - 69) / 12.0f)), 90, 60, v < 2);
    paintCell(v, s);
    savePattern();
    if (AudioService::patternStep() >= 0) AudioService::playPattern(pat_, true);
  }

  void togglePattern() {
    if (AudioService::patternStep() >= 0) {
      AudioService::stop();
    } else {
      s_pl.active = false;
      AudioService::playPattern(pat_, true);
    }
  }

  void tickChiptune() {
    if (!patBtn_) return;
    int8_t step = AudioService::patternStep();
    Ui::setButtonText(patBtn_, step >= 0 ? LV_SYMBOL_STOP " Stop pattern" : LV_SYMBOL_PLAY " Play pattern");
    if (step == lastStep_) return;
    for (int v = 0; v < kVoices; ++v) {
      if (lastStep_ >= 0 && cells_[v][lastStep_]) lv_obj_set_style_border_width(cells_[v][lastStep_], 0, 0);
      if (step >= 0 && cells_[v][step]) lv_obj_set_style_border_width(cells_[v][step], 2, 0);
    }
    lastStep_ = step;
  }

  // ------------------------------------------------------------ recorder
  void buildRecorder() {
    lv_obj_t *card = Ui::card(page_);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(card, 8, 0);
    recTime_ = Ui::label(card, "0:00", Theme::big());
    recLevel_ = Ui::progressBar(card, 240, 10);
    lv_bar_set_range(recLevel_, 0, 100);
    recBtn_ = Ui::button(card, LV_SYMBOL_AUDIO " Record", true, [](void *ud) { static_cast<MusicApp *>(ud)->toggleRecord(); }, this);
    lv_obj_set_width(recBtn_, 200);
    char where[80];
    snprintf(where, sizeof(where), "16 kHz mono WAV in %s", recDir());
    Ui::label(card, where, Theme::small());
    recList_ = Ui::column(page_, 4);
    lv_obj_set_width(recList_, lv_pct(100));
    lv_obj_set_flex_grow(recList_, 1);
    lv_obj_set_style_pad_all(recList_, 0, 0);
    fillRecordings();
  }

  void fillRecordings() {
    if (!recList_ || !recs_) return;
    lv_obj_clean(recList_);
    nRecs_ = Storage::listDir(recDir(), recs_, kMaxRecs);
    int shown = 0;
    for (int i = nRecs_ - 1; i >= 0; --i) { // newest names last -> show newest first
      const DirEntry &e = recs_[i];
      if (e.isDir || !Storage::hasExt(e.name, "wav")) continue;
      char p[200], sub[48];
      Storage::joinPath(p, sizeof(p), recDir(), e.name);
      AudioService::WavInfo wi;
      uint32_t ms = AudioService::probeWav(p, wi) && wi.rate ? (uint32_t)((uint64_t)wi.dataBytes * 1000 / (wi.rate * wi.channels * (wi.bits / 8))) : 0;
      char d[12];
      fmtTime(ms, d, sizeof(d));
      snprintf(sub, sizeof(sub), "%s  \xE2\x80\xA2  %lu KB", d, (unsigned long)((e.size + 1023) / 1024));
      Ui::RowOpts o;
      o.symbol = LV_SYMBOL_PLAY;
      o.subtitle = sub;
      rctx_[i] = Ctx{this, i};
      lv_obj_t *row = Ui::listRow(recList_, e.name, o,
                                  [](void *ud) {
                                    auto *c = static_cast<Ctx *>(ud);
                                    c->app->playRecording(c->idx);
                                  },
                                  &rctx_[i]);
      lv_obj_add_event_cb(
          row,
          [](lv_event_t *ev) {
            lv_indev_wait_release(lv_indev_get_act());
            auto *c = static_cast<Ctx *>(lv_event_get_user_data(ev));
            c->app->recMenu(c->idx);
          },
          LV_EVENT_LONG_PRESSED, &rctx_[i]);
      ++shown;
    }
    if (!shown) Ui::emptyState(recList_, IconId::Mic, "No recordings yet.");
  }

  void playRecording(int i) {
    char p[200];
    Storage::joinPath(p, sizeof(p), recDir(), recs_[i].name);
    s_pl.active = false;
    AudioService::playWav(p);
  }

  void recMenu(int i) {
    menuIdx_ = i;
    static const char *const items[] = {"Play", "Delete"};
    Ui::actionSheet(recs_[i].name, items, 2,
                    [](void *ud, int k) {
                      auto *self = static_cast<MusicApp *>(ud);
                      if (k == 0) {
                        self->playRecording(self->menuIdx_);
                        return;
                      }
                      Ui::confirm("Delete recording", "Delete this recording permanently?", "Delete",
                                  [](void *u) {
                                    auto *s = static_cast<MusicApp *>(u);
                                    char p[200];
                                    Storage::joinPath(p, sizeof(p), recDir(), s->recs_[s->menuIdx_].name);
                                    if (AudioService::mainActive()) AudioService::stop();
                                    if (!Storage::remove(p)) Toast::show(ToastKind::Error, "Delete failed");
                                    lv_async_call(asyncRecs, s);
                                  },
                                  self, true);
                    },
                    this);
  }

  void toggleRecord() {
    if (AudioService::state() == AudioPlayState::Recording) {
      AudioService::stopRecord();
      Ui::setButtonText(recBtn_, LV_SYMBOL_AUDIO " Record");
      Toast::show(ToastKind::Success, "Recording saved");
      lv_async_call(asyncRecs, this);
      return;
    }
    Storage::mkdirs(recDir());
    FsUsage u = Storage::usage(Storage::sdMounted() ? SD_ROOT : FS_ROOT);
    if (u.total && u.total - u.used < 64 * 1024) {
      Toast::show(ToastKind::Error, "Storage is almost full");
      return;
    }
    time_t now = TimeService::now();
    struct tm tm;
    localtime_r(&now, &tm);
    char stamp[24], p[96];
    strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &tm);
    snprintf(p, sizeof(p), "%s/rec_%s.wav", recDir(), stamp);
    s_pl.active = false;
    AudioService::startRecord(p);
    Ui::setButtonText(recBtn_, LV_SYMBOL_STOP " Stop");
  }

  void tickRecorder() {
    if (!recLevel_) return;
    lv_bar_set_value(recLevel_, AudioService::inputLevel(), LV_ANIM_ON);
    bool rec = AudioService::state() == AudioPlayState::Recording;
    char t[16];
    fmtTime(rec ? AudioService::recordedMs() : 0, t, sizeof(t));
    lv_label_set_text(recTime_, t);
    lv_obj_set_style_text_color(recTime_, rec ? Theme::pal().error : Theme::pal().text, 0);
    Ui::setButtonText(recBtn_, rec ? LV_SYMBOL_STOP " Stop" : LV_SYMBOL_AUDIO " Record");
  }

  void tick() {
    if (tab_ == 0) tickLibrary();
    else if (tab_ == 1) tickChiptune();
    else tickRecorder();
  }
};
} // namespace

AppBase *createMusicApp() { return new (std::nothrow) MusicApp(); }
