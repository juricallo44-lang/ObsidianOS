#include "TasksApp.h"

#include <esp_heap_caps.h>
#include <new>
#include <stdio.h>
#include <string.h>

#include "AppKit.h"
#include "Settings.h"
#include "Storage.h"
#include "TimeService.h"
#include "Toast.h"

namespace {
constexpr int kMax = 200;
constexpr int kPage = 50;
constexpr const char *kPath = FS_ROOT "/tasks.json";
const char *const kPriName[3] = {"High", "Med", "Low"};

struct Task {
  uint32_t id;
  char title[80];
  uint8_t pri; // 0 high, 1 med, 2 low
  bool done;
  time_t due;  // local midnight, 0 = none
  time_t created;
};

lv_color_t priColor(uint8_t p) {
  return p == 0 ? Theme::pal().error : p == 1 ? Theme::pal().warning : Theme::pal().success;
}

class TasksApp : public AppBase {
public:
  AppId id() const override { return AppId::Tasks; }
  const char *title() const override { return "Tasks"; }

  ~TasksApp() override {
    heap_caps_free(tasks_);
    heap_caps_free(order_);
  }

  void onCreate(lv_obj_t *root, const Intent &) override {
    root_ = root;
    tasks_ = static_cast<Task *>(heap_caps_calloc(kMax, sizeof(Task), MALLOC_CAP_SPIRAM));
    order_ = static_cast<int16_t *>(heap_caps_calloc(kMax, sizeof(int16_t), MALLOC_CAP_SPIRAM));
    filter_ = (int)Settings::getInt("tasks", "filter", 1);
    sort_ = (int)Settings::getInt("tasks", "sort", 0);
    load();
    Ui::header(root, "Tasks", LV_SYMBOL_PLUS, [](void *ud) { static_cast<TasksApp *>(ud)->editTask(-1); }, this);
    lv_obj_t *bar = Ui::row(root, 8);
    lv_obj_set_width(bar, 296);
    lv_obj_set_pos(bar, 12, Ui::kHeaderH);
    static const char *const kFilters[] = {"All", "Active", "Done"};
    lv_obj_t *tabs = Ui::tabs(bar, kFilters, 3, filter_,
                              [](void *ud, int i) {
                                TasksApp *self = static_cast<TasksApp *>(ud);
                                self->filter_ = i;
                                self->shown_ = kPage;
                                self->refresh();
                              },
                              this);
    lv_obj_set_flex_grow(tabs, 1);
    lv_obj_t *dd = Ui::dropdown(bar, "Priority\nDue date", sort_,
                                [](void *ud, int i) {
                                  TasksApp *self = static_cast<TasksApp *>(ud);
                                  self->sort_ = i;
                                  self->refresh();
                                },
                                this);
    lv_obj_set_width(dd, 110);
    list_ = Ui::column(root, 6);
    lv_obj_set_size(list_, 320, 432 - Ui::kHeaderH - 46);
    lv_obj_set_pos(list_, 0, Ui::kHeaderH + 46);
    lv_obj_set_scroll_dir(list_, LV_DIR_VER);
    refresh();
  }

  void onPause() override {
    if (dirty_) save();
    Settings::setInt("tasks", "filter", filter_);
    Settings::setInt("tasks", "sort", sort_);
  }
  void onDestroy() override {
    lv_async_call_cancel(asyncRefresh, this);
    onPause();
  }

private:
  struct RowCtx {
    TasksApp *app;
    int idx;
  };
  lv_obj_t *root_ = nullptr;
  lv_obj_t *list_ = nullptr;
  Task *tasks_ = nullptr;
  int16_t *order_ = nullptr;
  int count_ = 0;
  int filter_ = 1;
  int sort_ = 0;
  int shown_ = kPage;
  bool dirty_ = false;
  uint32_t nextId_ = 1;
  RowCtx ctx_[kMax];
  Task undo_;
  // editor state
  int editIdx_ = -1;
  int editPri_ = 1;
  time_t editDue_ = 0;
  lv_obj_t *editTitle_ = nullptr;
  lv_obj_t *editDueLbl_ = nullptr;

  // ------------------------------------------------------------ storage
  void load() {
    count_ = 0;
    if (!tasks_) return;
    JsonDocument doc(Json::psram());
    Storage::loadJson(kPath, doc);
    for (JsonObject o : doc["items"].as<JsonArray>()) {
      if (count_ >= kMax) break;
      Task &t = tasks_[count_++];
      t.id = o["id"] | 0u;
      strlcpy(t.title, o["t"] | "", sizeof(t.title));
      t.pri = (uint8_t)((o["p"] | 1) % 3);
      t.done = o["d"] | false;
      t.due = (time_t)(o["due"] | 0LL);
      t.created = (time_t)(o["c"] | 0LL);
      if (t.id >= nextId_) nextId_ = t.id + 1;
    }
  }

  void save() {
    JsonDocument doc(Json::psram());
    JsonArray arr = doc["items"].to<JsonArray>();
    for (int i = 0; i < count_; ++i) {
      JsonObject o = arr.add<JsonObject>();
      o["id"] = tasks_[i].id;
      o["t"] = tasks_[i].title;
      o["p"] = tasks_[i].pri;
      o["d"] = tasks_[i].done;
      o["due"] = (long long)tasks_[i].due;
      o["c"] = (long long)tasks_[i].created;
    }
    if (Storage::saveJson(kPath, doc)) dirty_ = false;
    else Toast::error("Could not save tasks");
  }

  void changed() {
    dirty_ = true;
    save();
  }

  // ------------------------------------------------------------ list
  bool before(const Task &a, const Task &b) const {
    if (a.done != b.done) return !a.done; // open tasks first in "All"
    if (sort_ == 1) {
      if ((a.due != 0) != (b.due != 0)) return a.due != 0;
      if (a.due != b.due) return a.due < b.due;
      if (a.pri != b.pri) return a.pri < b.pri;
    } else {
      if (a.pri != b.pri) return a.pri < b.pri;
      if ((a.due != 0) != (b.due != 0)) return a.due != 0;
      if (a.due != b.due) return a.due < b.due;
    }
    return a.created < b.created;
  }

  void refresh() {
    lv_obj_clean(list_);
    if (!tasks_ || !order_) {
      Ui::labelWrap(list_, "Not enough memory to open Tasks.", Theme::error());
      return;
    }
    int n = 0;
    for (int i = 0; i < count_; ++i) {
      bool ok = filter_ == 0 || (filter_ == 1 && !tasks_[i].done) || (filter_ == 2 && tasks_[i].done);
      if (ok) order_[n++] = (int16_t)i;
    }
    for (int a = 1; a < n; ++a) {
      int16_t v = order_[a];
      int b = a - 1;
      while (b >= 0 && before(tasks_[v], tasks_[order_[b]])) {
        order_[b + 1] = order_[b];
        --b;
      }
      order_[b + 1] = v;
    }
    if (!n) {
      static const char *const kEmpty[] = {"No tasks yet. Tap + to add one.", "Nothing left to do.",
                                           "No finished tasks yet."};
      Ui::emptyState(list_, IconId::Tasks, kEmpty[filter_]);
      return;
    }
    int lim = n < shown_ ? n : shown_;
    for (int k = 0; k < lim; ++k) addRow(order_[k]);
    if (n > lim) {
      char more[32];
      snprintf(more, sizeof(more), "Show more (%d)", n - lim);
      lv_obj_t *b = Ui::button(list_, more, false,
                               [](void *ud) {
                                 TasksApp *self = static_cast<TasksApp *>(ud);
                                 self->shown_ += kPage;
                                 self->refresh();
                               },
                               this);
      lv_obj_set_width(b, lv_pct(100));
    }
    int open = 0;
    for (int i = 0; i < count_; ++i) open += !tasks_[i].done;
    char foot[48];
    snprintf(foot, sizeof(foot), "%d open \xE2\x80\xA2 %d done \xE2\x80\xA2 swipe left to delete", open, count_ - open);
    lv_obj_t *f = Ui::label(list_, foot, Theme::small());
    lv_obj_set_width(f, lv_pct(100));
    lv_obj_set_style_text_align(f, LV_TEXT_ALIGN_CENTER, 0);
  }

  void addRow(int i) {
    Task &t = tasks_[i];
    ctx_[i] = RowCtx{this, i};
    lv_obj_t *row = lv_obj_create(list_);
    lv_obj_remove_style_all(row);
    lv_obj_add_style(row, Theme::tile(), 0);
    lv_obj_add_style(row, Theme::tilePressed(), LV_STATE_PRESSED);
    lv_obj_set_style_radius(row, 12, 0);
    lv_obj_set_size(row, lv_pct(100), 58);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *stripe = lv_obj_create(row);
    lv_obj_remove_style_all(stripe);
    lv_obj_set_style_bg_opa(stripe, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(stripe, priColor(t.pri), 0);
    lv_obj_set_style_radius(stripe, 2, 0);
    lv_obj_set_size(stripe, 4, 38);
    lv_obj_align(stripe, LV_ALIGN_LEFT_MID, 8, 0);
    lv_obj_clear_flag(stripe, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *cb = lv_checkbox_create(row);
    lv_checkbox_set_text(cb, "");
    lv_obj_align(cb, LV_ALIGN_LEFT_MID, 20, 0);
    lv_obj_set_style_border_color(cb, Theme::pal().muted, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(cb, Theme::pal().accent, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_border_color(cb, Theme::pal().accent, LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_radius(cb, 6, LV_PART_INDICATOR);
    lv_obj_set_ext_click_area(cb, 10);
    if (t.done) lv_obj_add_state(cb, LV_STATE_CHECKED);
    lv_obj_add_event_cb(
        cb,
        [](lv_event_t *e) {
          RowCtx *c = static_cast<RowCtx *>(lv_event_get_user_data(e));
          c->app->toggleDone(c->idx, lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
        },
        LV_EVENT_VALUE_CHANGED, &ctx_[i]);

    lv_obj_t *title = lv_label_create(row);
    lv_label_set_text(title, t.title);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_set_width(title, 230);
    lv_obj_add_style(title, t.done ? Theme::muted() : Theme::text(), 0);
    lv_obj_set_style_text_font(title, Theme::font16(), 0);
    if (t.done) lv_obj_set_style_text_decor(title, LV_TEXT_DECOR_STRIKETHROUGH, 0);
    lv_obj_t *sub = lv_label_create(row);
    char subText[48];
    describe(t, subText, sizeof(subText));
    lv_label_set_text(sub, subText);
    lv_obj_add_style(sub, Theme::small(), 0);
    if (!t.done && t.due && t.due < Kit::dayStart(TimeService::now()))
      lv_obj_set_style_text_color(sub, Theme::pal().error, 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 58, 9);
    lv_obj_align(sub, LV_ALIGN_TOP_LEFT, 58, 32);

    lv_obj_add_event_cb(
        row,
        [](lv_event_t *e) {
          RowCtx *c = static_cast<RowCtx *>(lv_event_get_user_data(e));
          lv_event_code_t code = lv_event_get_code(e);
          if (code == LV_EVENT_GESTURE) {
            lv_indev_t *in = lv_indev_get_act();
            if (in && lv_indev_get_gesture_dir(in) == LV_DIR_LEFT) {
              lv_indev_wait_release(in);
              c->app->removeTask(c->idx);
            }
          } else if (code == LV_EVENT_CLICKED) {
            c->app->editTask(c->idx);
          }
        },
        LV_EVENT_ALL, &ctx_[i]); // CLICKED edits, a left swipe deletes
  }

  void describe(const Task &t, char *out, size_t cap) const {
    if (!t.due) {
      snprintf(out, cap, "%s priority", kPriName[t.pri]);
      return;
    }
    time_t today = Kit::dayStart(TimeService::now());
    long days = (long)((t.due - today) / 86400);
    char when[24];
    if (days == 0) strlcpy(when, "today", sizeof(when));
    else if (days == 1) strlcpy(when, "tomorrow", sizeof(when));
    else if (days == -1) strlcpy(when, "yesterday", sizeof(when));
    else {
      struct tm tm;
      TimeService::localFrom(t.due, tm);
      TimeService::formatDate(when, sizeof(when), tm);
    }
    snprintf(out, cap, "%s \xE2\x80\xA2 due %s%s", kPriName[t.pri], when, (!t.done && days < 0) ? " (overdue)" : "");
  }

  static void asyncRefresh(void *ud) { static_cast<TasksApp *>(ud)->refresh(); }

  // called from the row's own events: rebuild the list on the next cycle
  void toggleDone(int i, bool done) {
    tasks_[i].done = done;
    changed();
    lv_async_call(asyncRefresh, this);
  }

  void removeTask(int i) {
    undo_ = tasks_[i];
    memmove(&tasks_[i], &tasks_[i + 1], sizeof(Task) * (size_t)(count_ - i - 1));
    --count_;
    changed();
    lv_async_call(asyncRefresh, this);
    char msg[64];
    snprintf(msg, sizeof(msg), "Deleted \"%.40s\"", undo_.title);
    Kit::undoBar(root_, msg,
                 [](void *ud) {
                   TasksApp *self = static_cast<TasksApp *>(ud);
                   if (self->count_ >= kMax) return;
                   self->tasks_[self->count_++] = self->undo_;
                   self->changed();
                   self->refresh();
                 },
                 this);
  }

  // ------------------------------------------------------------ editor sheet
  void editTask(int i) {
    if (i < 0 && count_ >= kMax) {
      Toast::warning("Task list is full (200)");
      return;
    }
    editIdx_ = i;
    editPri_ = i >= 0 ? tasks_[i].pri : 1;
    editDue_ = i >= 0 ? tasks_[i].due : 0;
    lv_obj_t *box = Ui::sheet(i >= 0 ? "Edit task" : "New task", 330);
    lv_obj_add_event_cb(
        box,
        [](lv_event_t *e) {
          TasksApp *self = static_cast<TasksApp *>(lv_event_get_user_data(e));
          self->editTitle_ = self->editDueLbl_ = nullptr;
        },
        LV_EVENT_DELETE, this);
    editTitle_ = Ui::input(box, "What needs doing?", Ui::InputKind::Text, sizeof(Task::title) - 1);
    if (i >= 0) lv_textarea_set_text(editTitle_, tasks_[i].title);
    Ui::label(box, "Priority", Theme::small());
    Ui::tabs(box, kPriName, 3, editPri_, [](void *ud, int p) { static_cast<TasksApp *>(ud)->editPri_ = p; }, this);
    lv_obj_t *r = Ui::row(box, 8);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    editDueLbl_ = Ui::label(r, "", Theme::text());
    lv_obj_set_flex_grow(editDueLbl_, 1);
    Ui::button(r, "Due date", false,
               [](void *ud) {
                 TasksApp *self = static_cast<TasksApp *>(ud);
                 Kit::pickDate("Due date", self->editDue_ ? self->editDue_ : TimeService::now(),
                               [](void *u, time_t t) {
                                 TasksApp *s = static_cast<TasksApp *>(u);
                                 s->editDue_ = Kit::dayStart(t);
                                 s->showDue();
                               },
                               self);
               },
               this);
    Ui::iconButton(r, LV_SYMBOL_CLOSE,
                   [](void *ud) {
                     TasksApp *self = static_cast<TasksApp *>(ud);
                     self->editDue_ = 0;
                     self->showDue();
                   },
                   this, 40);
    showDue();
    lv_obj_t *save = Ui::button(box, "Save", true, [](void *ud) { static_cast<TasksApp *>(ud)->commitEdit(); }, this);
    lv_obj_set_width(save, lv_pct(100));
    if (i < 0) lv_event_send(editTitle_, LV_EVENT_FOCUSED, nullptr);
  }

  void showDue() {
    if (!editDueLbl_) return;
    if (!editDue_) {
      lv_label_set_text(editDueLbl_, "No due date");
      return;
    }
    char d[24];
    struct tm tm;
    TimeService::localFrom(editDue_, tm);
    TimeService::formatDate(d, sizeof(d), tm);
    lv_label_set_text_fmt(editDueLbl_, "Due %s", d);
  }

  void commitEdit() {
    if (!editTitle_) return;
    char title[80];
    Kit::firstLine(lv_textarea_get_text(editTitle_), title, sizeof(title));
    if (!title[0]) {
      Toast::warning("Give the task a title");
      return;
    }
    Task *t;
    if (editIdx_ >= 0) {
      t = &tasks_[editIdx_];
    } else {
      t = &tasks_[count_++];
      memset(t, 0, sizeof(*t));
      t->id = nextId_++;
      t->created = TimeService::now();
    }
    strlcpy(t->title, title, sizeof(t->title));
    t->pri = (uint8_t)editPri_;
    t->due = editDue_;
    editTitle_ = editDueLbl_ = nullptr;
    Ui::closeModal();
    changed();
    refresh();
  }
};
} // namespace

AppBase *createTasksApp() { return new (std::nothrow) TasksApp(); }
