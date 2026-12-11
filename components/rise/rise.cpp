#include "rise.h"
#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace esphome::rise {

using tessera::Font;
namespace ui = tessera::ui;

// Icons of Tessera's set.
static constexpr uint32_t ICON_ALARM = 0xF0020, ICON_SNOOZE = 0xF04B2, ICON_UP = 0xF0143, ICON_DOWN = 0xF0140,
                          ICON_LEFT = 0xF0141, ICON_RIGHT = 0xF0142, ICON_PLUS = 0xF0415, ICON_MINUS = 0xF0374;
// How long an alarm rings before it stops by itself, and how often its popup comes back after it was closed.
static constexpr uint32_t RING_SECONDS = 3600, POPUP_AGAIN = 60, ENABLE_AFTER = 2;
// How long a queued action waits, counted from the first interval after it was queued: that interval comes after any
// redraw the event caused (the loop that sends the status is held up by it too), so 500-750 ms after the status.
static constexpr uint32_t START_AFTER_MS = 500;
// The ring kept in flash (KeptRing): its preference's key.
static constexpr uint32_t KEPT_KEY = 0x41434B31;
// How long the popup's icon pulses: the glass draws a moving part again in every frame, so it stops while it rings on.
static constexpr int PULSE_SECONDS = 30;
// The alarm tones: how often each one sounds (its gap is silence the player adds), and how loud. The volume starts at
// VOLUME_FIRST and goes up by VOLUME_STEP every STEP_SECONDS to VOLUME_TOP (never quieter than the screen: Tessera's
// rule). The tone goes quiet after QUIET_SECONDS while the ring goes on; an alarm without a tone whose At ring action
// could not reach Home Assistant for FALLBACK_SECONDS rings with the first tone.
static constexpr uint32_t TONE_SPAN_MS[TONES] = {1000, 2000, 1500};
static constexpr float VOLUME_FIRST = 0.4f, VOLUME_STEP = 0.1f, VOLUME_TOP = 0.9f;
static constexpr uint32_t STEP_SECONDS = 15, QUIET_SECONDS = 15 * 60, FALLBACK_SECONDS = 30;
// The week as the screen shows it, Monday first: weekday numbers of tessera::LocalTime (1 Sunday ... 7 Saturday).
static constexpr int WEEK[7] = {2, 3, 4, 5, 6, 7, 1};

static void shown(lv_obj_t *part, bool on) {
  if (!part) return;
  if (on) lv_obj_remove_flag(part, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(part, LV_OBJ_FLAG_HIDDEN);
}
static void fill(lv_obj_t *block, theme::Role role) { lv_obj_set_style_bg_color(block, ui::color(role), 0); }
static void copy(char *to, size_t size, const char *from) { snprintf(to, size, "%s", from ? from : ""); }
static bool inside(tessera::Point p, int x, int y, int w, int h) { return p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }

// What a target is, by its domain.
enum class Kind : uint8_t { NONE, AUTOMATION, SCRIPT, HELPER };
static Kind kind_of(const char *entity) {
  if (!strncmp(entity, "automation.", 11)) return Kind::AUTOMATION;
  if (!strncmp(entity, "script.", 7)) return Kind::SCRIPT;
  if (!strncmp(entity, "input_boolean.", 14)) return Kind::HELPER;
  return Kind::NONE;
}

// The slot line writes an action with a short domain ("a:wake_up"), so four entity ids fit in 255 characters.
static void shorten(char *to, size_t size, const char *entity) {
  switch (kind_of(entity)) {
    case Kind::AUTOMATION: snprintf(to, size, "a:%s", entity + 11); break;
    case Kind::SCRIPT: snprintf(to, size, "s:%s", entity + 7); break;
    case Kind::HELPER: snprintf(to, size, "h:%s", entity + 14); break;
    default: copy(to, size, entity); break;
  }
}
// And reads both forms: the short one, and the whole entity id of 0.1.x lines.
static void expand(char *to, size_t size, const std::string &part) {
  if (part.size() > 2 && part[1] == ':') {
    const char *domain = part[0] == 'a' ? "automation." : part[0] == 's' ? "script." : part[0] == 'h' ? "input_boolean." : nullptr;
    if (domain) {
      snprintf(to, size, "%s%s", domain, part.c_str() + 2);
      return;
    }
  }
  copy(to, size, part.c_str());
}

// A label in the middle of a block (a key): its words, in one line, as wide as the block.
static lv_obj_t *key_word(lv_obj_t *key, Font font, theme::Role role) {
  lv_obj_t *word = ui::label(key, font, role);
  lv_obj_set_style_text_align(word, LV_TEXT_ALIGN_CENTER, 0);
  return word;
}
static void place_key(lv_obj_t *key, lv_obj_t *word, int x, int y, int w, int h) {
  lv_obj_set_pos(key, x, y);
  lv_obj_set_size(key, std::max(1, w), std::max(1, h));
  lv_obj_set_width(word, std::max(1, w - ui::px(8)));
  lv_obj_center(word);
}

// The top of a digit within its label, and its height: the colon's two dots stand at a third and two thirds of it.
static void digit_box(Font font, int *top, int *height) {
  const lv_font_t *face = ui::font(font);
  lv_font_glyph_dsc_t g;
  if (face && lv_font_get_glyph_dsc(face, &g, '0', 0)) {
    *height = g.box_h;
    *top = lv_font_get_line_height(face) - face->base_line - (g.box_h + g.ofs_y);
  } else {
    *height = ui::line_height(font) * 7 / 10;
    *top = ui::line_height(font) * 2 / 10;
  }
}

// A time drawn as a clock draws it: the hours, a colon of two dots, the minutes, and AM or PM small beside them.
struct ClockFace {
  lv_obj_t *hours{}, *minutes{}, *dots[2]{}, *half{};

  void make(lv_obj_t *parent) {
    hours = ui::label(parent, Font::DIGITS, theme::INK);
    minutes = ui::label(parent, Font::DIGITS, theme::INK);
    for (auto &dot : dots) {
      dot = ui::block(parent, theme::INK);
      lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    }
    half = ui::label(parent, Font::BODY, theme::MUTED);
  }
  void show(bool on) {
    shown(hours, on);
    shown(minutes, on);
    shown(dots[0], on);
    shown(dots[1], on);
    shown(half, on);
  }
  // The largest face that fits `width` x `room`; the time in the middle of that room, from `top`.
  void paint(const Rise *plugin, int hour, int minute, bool h24, int width, int top, int room, theme::Role ink) {
    char mm[4];
    snprintf(mm, sizeof(mm), "%02d", minute);
    const std::string hh = plugin->hour_text(hour, h24), half_words = h24 ? "" : plugin->half_text(hour);
    Font face = Font::TITLE;
    int gap = 0, dot = 0, total = 0;
    for (Font f : {Font::DIGITS, Font::VALUE, Font::HEADLINE, Font::TITLE}) {
      const int lh = ui::line_height(f);
      gap = std::max(ui::px(2), lh / 12);
      dot = std::max(ui::px(3), lh / 10);
      total = ui::text_width(hh, f) + ui::text_width(mm, f) + gap * 2 + dot +
              (h24 ? 0 : gap + ui::text_width(half_words, Font::BODY));
      face = f;
      if (total <= width && lh <= room) break;
    }
    const int lh = ui::line_height(face), y = top + std::max(0, (room - lh) / 2);
    int x = std::max(0, (width - total) / 2);
    for (lv_obj_t *part : {hours, minutes}) {
      ui::set_font(part, face);
      ui::set_color(part, ink);
      lv_obj_set_height(part, lh);
    }
    ui::set_text(hours, hh);
    ui::set_text(minutes, mm);
    const int hw = ui::text_width(hh, face) + 1, mw = ui::text_width(mm, face) + 1;
    lv_obj_set_width(hours, hw);
    lv_obj_set_width(minutes, mw);
    lv_obj_set_pos(hours, x, y);
    x += hw + gap - 1;
    int dt = 0, dh = 0;
    digit_box(face, &dt, &dh);
    for (int i = 0; i < 2; ++i) {
      lv_obj_set_size(dots[i], dot, dot);
      lv_obj_set_pos(dots[i], x, y + dt + dh * (i ? 8 : 3) / 10 - dot / 2);
      fill(dots[i], ink);
    }
    x += dot + gap;
    lv_obj_set_pos(minutes, x, y);
    x += mw;
    ui::set_text(half, half_words);
    shown(half, !h24);
    if (!h24) {
      const int bw = ui::text_width(half_words, Font::BODY) + 1;
      lv_obj_set_size(half, bw, ui::line_height(Font::BODY));
      // On the digits' baseline.
      lv_obj_set_pos(half, x + gap, y + dt + dh - ui::line_height(Font::BODY) + ui::px(2));
      ui::set_color(half, theme::MUTED);
    }
  }
};

// ======================================================================================================================
// The tile: the next alarm; Snooze and Stop while one rings; the time it rings again while it is snoozed.
// ======================================================================================================================
class AlarmTile : public tessera::Tile {
 public:
  explicit AlarmTile(Rise *plugin) : plugin_(plugin) {}

  void create(const tessera::TileContext &c) override {
    width_ = c.width;
    height_ = c.height;
    tile_ = c.tile;
    copy(clock_, sizeof(clock_), c.options["clock"] | "screen");
    for (int i = 0; i < MAX_TARGETS; ++i) {
      char id[12];
      snprintf(id, sizeof(id), "action_%d", i + 1);
      copy(targets_[i], sizeof(targets_[i]), c.options[id] | "");
      plugin_->learn_target(i, targets_[i], "");
    }
    plugin_->learn_helper(c.options["snooze_helper"] | "");
    plugin_->set_clock(clock_);

    head_ = ui::label(c.parent, Font::BODY, theme::MUTED);
    lv_obj_set_style_text_align(head_, LV_TEXT_ALIGN_CENTER, 0);
    icon_ = ui::label(c.parent, Font::ICON, theme::MUTED);
    lv_obj_set_style_text_align(icon_, LV_TEXT_ALIGN_CENTER, 0);
    ui::set_text(icon_, ui::icon(ICON_ALARM));
    face_.make(c.parent);
    foot_ = ui::label(c.parent, Font::BODY, theme::MUTED);
    lv_obj_set_style_text_align(foot_, LV_TEXT_ALIGN_CENTER, 0);
    key_[0] = ui::block(c.parent, theme::KEY);
    word_[0] = key_word(key_[0], Font::BODY_LARGE, theme::INK);
    key_[1] = ui::block(c.parent, theme::ACCENT);
    word_[1] = key_word(key_[1], Font::BODY_LARGE, theme::ON_ACCENT);
  }

  // The names of the targets: the tile's options hold their entity ids, the data their names.
  void on_state(JsonObjectConst data) override {
    JsonObjectConst entities = data["entities"];
    for (int i = 0; i < MAX_TARGETS; ++i) {
      char id[12];
      snprintf(id, sizeof(id), "action_%d", i + 1);
      plugin_->learn_target(i, targets_[i], entities[id]["name"] | "");
    }
  }

  void on_tick(uint32_t epoch) override {
    const bool h24 = plugin_->clock24(clock_);
    keys_ = 0;
    if (plugin_->ring() == Ring::RINGING) paint_ringing(h24);
    else if (plugin_->ring() == Ring::SNOOZED) paint_snoozed(epoch, h24);
    else if (plugin_->ring() == Ring::LEADING) paint_leading(h24);
    else paint_next(epoch, h24);
  }

  void on_theme() override { on_tick(tessera::epoch()); }

  void on_tap() override {
    const tessera::Point p = tessera::tap_point();
    if (keys_ && p.x >= 0) {
      for (int i = 0; i < 2; ++i) {
        if (!(keys_ & (1 << i)) || !inside(p, key_x_[i], key_y_[i], key_w_[i], key_h_[i])) continue;
        if (i == 0) plugin_->snooze();
        else plugin_->stop();
        on_tick(tessera::epoch());
        return;
      }
      if (plugin_->ring() == Ring::RINGING) return;  // between the keys: nothing, so a sleepy tap does no harm
    }
    plugin_->set_clock(clock_);
    tessera::open_card(plugin_->plugin_id(), "alarms", "", tile_, plugin_->text("alarms"));
  }

 private:
  // A line of words across the tile, at `y`.
  void line(lv_obj_t *label, const std::string &words, Font font, theme::Role role, int y) {
    ui::set_font(label, font);
    ui::set_color(label, role);
    ui::set_text(label, words);
    lv_obj_set_size(label, width_, ui::line_height(font));
    lv_obj_set_pos(label, 0, y);
    shown(label, !words.empty());
  }

  void key(int i, const std::string &words, int x, int y, int w, int h) {
    place_key(key_[i], word_[i], x, y, w, h);
    fill(key_[i], i ? theme::ACCENT : theme::KEY);
    ui::set_color(word_[i], i ? theme::ON_ACCENT : theme::INK);
    ui::set_text(word_[i], words);
    shown(key_[i], true);
    key_x_[i] = x, key_y_[i] = y, key_w_[i] = w, key_h_[i] = h;
    keys_ |= 1 << i;
  }

  // The next alarm: when, the time, and how it repeats.
  void paint_next(uint32_t epoch, bool h24) {
    shown(key_[0], false);
    shown(key_[1], false);
    Alarm next;
    int days = 0;
    const int slot = epoch ? plugin_->next(epoch, &days, &next) : -1;
    const int body = ui::line_height(Font::BODY);
    if (slot < 0) {
      face_.show(false);
      shown(head_, false);
      const int ih = ui::line_height(Font::ICON);
      const int top = std::max(0, (height_ - ih - body) / 2);
      lv_obj_set_size(icon_, width_, ih);
      lv_obj_set_pos(icon_, 0, top);
      ui::set_color(icon_, theme::MUTED);
      shown(icon_, true);
      line(foot_, plugin_->text(plugin_->count() ? "all_off" : "no_alarms"), Font::BODY, theme::MUTED, top + ih);
      return;
    }
    shown(icon_, false);
    // A tile one line high or so keeps the time alone; a taller one says when above it and how it repeats below.
    const bool lines = height_ >= ui::line_height(Font::HEADLINE) + body * 2;
    const int top = lines ? body : 0, room = height_ - (lines ? body * 2 : 0);
    if (lines) {
      line(head_, plugin_->day_text(days, epoch), Font::BODY, theme::MUTED, 0);
      std::string foot = plugin_->repeat_text(next.days);
      if (next.name[0] && width_ > ui::text_width(foot + " · " + next.name, Font::BODY)) foot += std::string(" · ") + next.name;
      line(foot_, foot, Font::BODY, theme::MUTED, height_ - body);
    } else {
      shown(head_, false);
      shown(foot_, false);
    }
    face_.show(true);
    face_.paint(plugin_, next.hour, next.minute, h24, width_, top, room, theme::INK);
  }

  // Ringing: the time it rang and its name above, Snooze and Stop under it.
  void paint_ringing(bool h24) {
    face_.show(false);
    shown(icon_, false);
    shown(foot_, false);
    const Alarm &a = plugin_->ringing();
    std::string head = plugin_->time_text(a.hour, a.minute, h24);
    if (a.name[0] && ui::text_width(head + " · " + a.name, Font::TITLE) <= width_) head += std::string(" · ") + a.name;
    const int th = ui::line_height(Font::TITLE), gap = ui::px(6), key_min = ui::line_height(Font::BODY_LARGE) + ui::px(8);
    const std::string snooze = plugin_->text("snooze"), stop = plugin_->text("stop");
    const int need = std::max(ui::text_width(snooze, Font::BODY_LARGE), ui::text_width(stop, Font::BODY_LARGE)) + ui::px(16);
    const bool side = width_ >= need * 2 + gap;
    // Keys one over the other need two keys' height under the time; a tile without it keeps the keys alone.
    const bool with_head = side ? height_ - th - gap >= key_min : height_ - th - gap * 2 >= key_min * 2;
    line(head_, with_head ? head : "", Font::TITLE, theme::INK, 0);
    const int top = with_head ? th + gap : 0, room = std::max(1, height_ - top);
    if (side || room < key_min * 2 + gap) {   // side by side
      const int w = (width_ - gap) / 2;
      key(0, snooze, 0, top, w, room);
      key(1, stop, w + gap, top, width_ - w - gap, room);
    } else {                           // one over the other
      const int h = (room - gap) / 2;
      key(0, snooze, 0, top, width_, h);
      key(1, stop, 0, top + h + gap, width_, room - h - gap);
    }
  }

  // Snoozed: when it rings again, and a Stop key when there is room.
  void paint_snoozed(uint32_t, bool h24) {
    const tessera::LocalTime until = tessera::local_time(plugin_->snooze_until());
    paint_waiting(plugin_->text("snoozed_until"), until.hour, until.minute, h24);
  }

  // The early start: its target already runs; "Waking up", the time it rings, and a Stop key when there is room.
  void paint_leading(bool h24) {
    const Alarm &a = plugin_->ringing();
    paint_waiting(plugin_->text("waking"), a.hour, a.minute, h24);
  }

  void paint_waiting(const std::string &head, int hour, int minute, bool h24) {
    shown(icon_, false);
    shown(foot_, false);
    shown(key_[0], false);
    const int body = ui::line_height(Font::BODY), gap = ui::px(6);
    const int kh = std::max(ui::line_height(Font::BODY_LARGE) + ui::px(10), ui::mm(7));
    const bool with_key = height_ >= body + ui::line_height(Font::TITLE) + kh + gap;
    line(head_, head, Font::BODY, theme::MUTED, 0);
    const int room = height_ - body - (with_key ? kh + gap : 0);
    face_.show(true);
    face_.paint(plugin_, hour, minute, h24, width_, body, room, theme::INK);
    if (with_key) key(1, plugin_->text("stop"), 0, height_ - kh, width_, kh);
    else shown(key_[1], false);
  }

  Rise *plugin_;
  int width_ = 0, height_ = 0, tile_ = -1;
  char clock_[8] = "screen";
  char targets_[MAX_TARGETS][64]{};
  lv_obj_t *head_{}, *icon_{}, *foot_{}, *key_[2]{}, *word_[2]{};
  ClockFace face_;
  int keys_ = 0, key_x_[2]{}, key_y_[2]{}, key_w_[2]{}, key_h_[2]{};
};

// ======================================================================================================================
// The card: the alarms in a list (a switch each, a row to add one), and one alarm to change.
// ======================================================================================================================
class AlarmsCard : public tessera::Card {
 public:
  explicit AlarmsCard(Rise *plugin) : plugin_(plugin) {}

  void open(const tessera::CardContext &c) override {
    parent_ = c.parent;
    width_ = c.width;
    height_ = c.height;
    h24_ = plugin_->h24();
    make_list();
    make_edit();
    make_actions();
    show_list();
  }

  void on_tick(uint32_t) override {
    if (view_ == LIST) paint_list();   // an alarm that rang once turns itself off; Home Assistant may change a slot
  }
  void on_theme() override {
    if (view_ == LIST) paint_list();
    else if (view_ == EDIT) paint_edit();
    else paint_actions();
  }

  bool on_back() override {
    if (view_ == LIST) return false;
    if (view_ == ACTIONS) show_edit();
    else show_list();
    return true;
  }

  void on_tap() override {
    const tessera::Point p = tessera::tap_point();
    if (p.x < 0) return;
    if (view_ == LIST) tap_list(p);
    else if (view_ == EDIT) tap_edit(p);
    else tap_actions(p);
  }

 private:
  static constexpr int MAX_ROWS = 7;
  enum Row : uint8_t { EMPTY, ALARM, ADD, PAGER };
  // The list; one alarm; its three actions (a second view of the editor: seven rows do not fit a small screen).
  enum View : uint8_t { LIST, EDIT, ACTIONS };
  // The rows of the actions view; SOUND only on a screen with the part sound (acts_).
  enum Act : uint8_t { BEFORE, LEAD, RING, AFTER, SOUND, ACTS };

  // ---- The list ----
  void make_list() {
    const int gap = ui::px(8);
    row_h_ = std::max(ui::mm(10), ui::line_height(Font::TITLE) + ui::line_height(Font::BODY) + gap * 2);
    rows_ = std::max(2, std::min(MAX_ROWS, height_ / row_h_));
    switch_h_ = std::max(ui::px(14), std::min(ui::mm(5), row_h_ / 2));
    switch_w_ = switch_h_ * 9 / 5;
    for (int r = 0; r < rows_; ++r) {
      line_[r] = ui::block(parent_, theme::LINE);
      lv_obj_set_style_radius(line_[r], 0, 0);
      time_[r] = ui::label(parent_, Font::TITLE, theme::INK);
      sub_[r] = ui::label(parent_, Font::BODY, theme::MUTED);
      track_[r] = ui::block(parent_, theme::TRACK);
      lv_obj_set_style_radius(track_[r], LV_RADIUS_CIRCLE, 0);
      knob_[r] = ui::block(parent_, theme::CARD);
      lv_obj_set_style_radius(knob_[r], LV_RADIUS_CIRCLE, 0);
    }
    prev_ = ui::label(parent_, Font::ICON_SMALL, theme::INK);
    ui::set_text(prev_, ui::icon(ICON_LEFT));
    next_ = ui::label(parent_, Font::ICON_SMALL, theme::INK);
    ui::set_text(next_, ui::icon(ICON_RIGHT));
    page_word_ = ui::label(parent_, Font::BODY, theme::MUTED);
    lv_obj_set_style_text_align(page_word_, LV_TEXT_ALIGN_CENTER, 0);
  }

  void show_list() {
    view_ = LIST;
    for (lv_obj_t *part : edit_parts_)
      if (part) shown(part, false);
    for (lv_obj_t *part : act_parts_)
      if (part) shown(part, false);
    paint_list();
  }

  void paint_list() {
    int used[MAX_ALARMS], n = 0;
    for (int s = 0; s < plugin_->slots(); ++s)
      if (plugin_->alarm(s).used) used[n++] = s;
    const bool add = plugin_->free_slot() >= 0;
    const int total = n + (add ? 1 : 0);
    const bool paged = total > rows_;
    per_ = paged ? rows_ - 1 : rows_;
    pages_ = paged ? (total + per_ - 1) / per_ : 1;
    page_ = std::min(page_, pages_ - 1);
    const int th = ui::line_height(Font::TITLE), bh = ui::line_height(Font::BODY);
    const int text_w = std::max(1, width_ - switch_w_ - ui::px(12));
    for (int r = 0; r < rows_; ++r) {
      const int y = r * row_h_, idx = page_ * per_ + r;
      row_[r] = EMPTY;
      if (paged && r == rows_ - 1) row_[r] = PAGER;
      else if (r < per_ && idx < n) row_[r] = ALARM, slot_[r] = used[idx];
      else if (r < per_ && idx == n && add) row_[r] = ADD;
      const bool alarm = row_[r] == ALARM;
      shown(line_[r], alarm || row_[r] == ADD);
      lv_obj_set_size(line_[r], width_, 1);
      lv_obj_set_pos(line_[r], 0, y + row_h_ - 1);
      fill(line_[r], theme::LINE);
      shown(sub_[r], alarm);
      shown(track_[r], alarm);
      shown(knob_[r], alarm);
      shown(time_[r], alarm || row_[r] == ADD);
      if (alarm) {
        const Alarm a = plugin_->alarm(slot_[r]);
        ui::set_font(time_[r], Font::TITLE);
        ui::set_text(time_[r], plugin_->time_text(a.hour, a.minute, h24_));
        ui::set_color(time_[r], a.on ? theme::INK : theme::MUTED);
        lv_obj_set_size(time_[r], text_w, th);
        const int top = y + (row_h_ - th - bh) / 2;
        lv_obj_set_pos(time_[r], 0, top);
        std::string sub = plugin_->repeat_text(a.days);
        if (a.name[0]) sub += std::string(" · ") + a.name;
        if (a.lead && a.before[0]) sub += std::string(" · ") + tessera::format(plugin_->text("early"), a.lead);
        if (plugin_->has_sound() && a.sound) sub += std::string(" · ") + tone_word(a.sound);   // last: cut first
        ui::set_text(sub_[r], sub);
        ui::set_color(sub_[r], theme::MUTED);
        lv_obj_set_size(sub_[r], text_w, bh);
        lv_obj_set_pos(sub_[r], 0, top + th);
        const int sx = width_ - switch_w_, sy = y + (row_h_ - switch_h_) / 2, k = switch_h_ - ui::px(4);
        lv_obj_set_size(track_[r], switch_w_, switch_h_);
        lv_obj_set_pos(track_[r], sx, sy);
        fill(track_[r], a.on ? theme::ACCENT : theme::TRACK);
        lv_obj_set_size(knob_[r], k, k);
        lv_obj_set_pos(knob_[r], a.on ? sx + switch_w_ - k - ui::px(2) : sx + ui::px(2), sy + ui::px(2));
        fill(knob_[r], a.on ? theme::ON_ACCENT : theme::CARD);
      } else if (row_[r] == ADD) {
        ui::set_font(time_[r], Font::BODY_LARGE);
        ui::set_text(time_[r], std::string("+  ") + plugin_->text("new_alarm"));
        ui::set_color(time_[r], theme::INK);
        const int lh = ui::line_height(Font::BODY_LARGE);
        lv_obj_set_size(time_[r], width_, lh);
        lv_obj_set_pos(time_[r], 0, y + (row_h_ - lh) / 2);
      }
    }
    const bool pager = paged;
    shown(prev_, pager && page_ > 0);
    shown(next_, pager && page_ < pages_ - 1);
    shown(page_word_, pager);
    if (pager) {
      const int y = (rows_ - 1) * row_h_, ih = ui::line_height(Font::ICON_SMALL), bh2 = ui::line_height(Font::BODY);
      lv_obj_set_pos(prev_, 0, y + (row_h_ - ih) / 2);
      lv_obj_set_pos(next_, width_ - ui::text_width(ui::icon(ICON_RIGHT), Font::ICON_SMALL), y + (row_h_ - ih) / 2);
      char words[32];
      snprintf(words, sizeof(words), "%d / %d", page_ + 1, pages_);
      ui::set_text(page_word_, words);
      const int chevron = ui::text_width(ui::icon(ICON_RIGHT), Font::ICON_SMALL) + ui::px(4);
      lv_obj_set_size(page_word_, std::max(1, width_ - chevron * 2), bh2);
      lv_obj_set_pos(page_word_, chevron, y + (row_h_ - bh2) / 2);
      ui::set_color(page_word_, theme::MUTED);
    }
  }

  void tap_list(tessera::Point p) {
    const int r = p.y / row_h_;
    if (r < 0 || r >= rows_) return;
    switch (row_[r]) {
      case ALARM: {
        Alarm a = plugin_->alarm(slot_[r]);
        if (p.x >= width_ - switch_w_ - ui::px(12)) {   // the switch, and a finger's width around it
          a.on = !a.on;
          plugin_->save(slot_[r], a);
          paint_list();
        } else {
          edit(slot_[r]);
        }
        break;
      }
      case ADD: edit(-1); break;
      case PAGER:
        if (p.x < width_ / 3 && page_ > 0) --page_;
        else if (p.x > width_ * 2 / 3 && page_ < pages_ - 1) ++page_;
        paint_list();
        break;
      default: break;
    }
  }

  // ---- One alarm ----
  void make_edit() {
    gap_ = ui::px(8);
    const int small = ui::px(4);
    // The largest digits that leave room for four rows of keys under them.
    for (Font f : {Font::DIGITS, Font::VALUE, Font::HEADLINE, Font::TITLE}) {
      digits_ = f;
      time_h_ = ui::line_height(Font::ICON_SMALL) * 2 + ui::line_height(f);
      const int rest = height_ - time_h_ - ui::line_height(Font::BODY) - small - gap_ * 4;
      key_h_ = std::min(ui::mm(9), rest / 4);
      if (key_h_ >= ui::line_height(Font::BODY_LARGE) + ui::px(8)) break;
    }
    key_h_ = std::max(key_h_, ui::line_height(Font::BODY_LARGE) + ui::px(4));
    // Rows from the top.
    time_y_ = 0;
    repeat_y_ = time_y_ + time_h_ + gap_;
    chips_y_ = repeat_y_ + ui::line_height(Font::BODY) + small;
    snooze_y_ = chips_y_ + key_h_ + gap_;
    action_y_ = snooze_y_ + key_h_ + gap_;
    buttons_y_ = action_y_ + key_h_ + gap_;

    // The time: hours, tens of minutes and minutes, each with a chevron up over it and down under it.
    const int digit = ui::text_width("0", digits_) + ui::px(2), lh = ui::line_height(digits_);
    const int dot = std::max(ui::px(3), lh / 10), colon = dot + gap_ * 2;
    col_w_[0] = digit * 2, col_w_[1] = digit, col_w_[2] = digit;
    half_w_ = h24_ ? 0 : std::max(ui::text_width("AM", Font::BODY_LARGE), ui::text_width("PM", Font::BODY_LARGE)) + ui::px(20);
    const int total = col_w_[0] + colon + col_w_[1] + small + col_w_[2] + (h24_ ? 0 : gap_ * 2 + half_w_);
    int x = std::max(0, (width_ - total) / 2);
    col_x_[0] = x;
    colon_x_ = x + col_w_[0] + gap_;
    col_x_[1] = x + col_w_[0] + colon;
    col_x_[2] = col_x_[1] + col_w_[1] + small;
    half_x_ = col_x_[2] + col_w_[2] + gap_ * 2;
    const int ih = ui::line_height(Font::ICON_SMALL);
    for (int i = 0; i < 3; ++i) {
      up_[i] = edit_label(Font::ICON_SMALL, theme::MUTED, col_x_[i], time_y_, col_w_[i], ih);
      ui::set_text(up_[i], ui::icon(ICON_UP));
      digit_[i] = edit_label(digits_, theme::INK, col_x_[i], time_y_ + ih, col_w_[i], lh);
      down_[i] = edit_label(Font::ICON_SMALL, theme::MUTED, col_x_[i], time_y_ + ih + lh, col_w_[i], ih);
      ui::set_text(down_[i], ui::icon(ICON_DOWN));
    }
    int dt = 0, dh = 0;
    digit_box(digits_, &dt, &dh);
    for (int i = 0; i < 2; ++i) {
      colon_[i] = edit_block(theme::INK, colon_x_, time_y_ + ih + dt + dh * (i ? 8 : 3) / 10 - dot / 2, dot, dot);
      lv_obj_set_style_radius(colon_[i], LV_RADIUS_CIRCLE, 0);
    }
    if (!h24_) {
      const int kh = ui::line_height(Font::BODY_LARGE) + ui::px(12);
      half_key_ = edit_block(theme::RAISED, half_x_, time_y_ + (time_h_ - kh) / 2, half_w_, kh);
      half_word_ = key_word(half_key_, Font::BODY_LARGE, theme::INK);
      lv_obj_set_width(half_word_, half_w_);
      lv_obj_center(half_word_);
      half_y_ = time_y_ + (time_h_ - kh) / 2, half_h_ = kh;
    }

    // How it repeats: a line of words, then a key per day.
    repeat_ = edit_label(Font::BODY, theme::MUTED, 0, repeat_y_, width_, ui::line_height(Font::BODY));
    chip_gap_ = small;
    chip_w_ = std::min(key_h_ * 3 / 2, (width_ - chip_gap_ * 6) / 7);
    chips_x_ = std::max(0, (width_ - chip_w_ * 7 - chip_gap_ * 6) / 2);
    for (int i = 0; i < 7; ++i) {
      chip_[i] = edit_block(theme::RAISED, chips_x_ + i * (chip_w_ + chip_gap_), chips_y_, chip_w_, key_h_);
      char key[12];
      snprintf(key, sizeof(key), "letter_%d", WEEK[i]);
      chip_word_[i] = key_word(chip_[i], Font::BODY_LARGE, theme::INK);
      lv_obj_set_width(chip_word_[i], chip_w_);
      lv_obj_center(chip_word_[i]);
      ui::set_text(chip_word_[i], plugin_->text(key));
    }

    // Snooze: its words on the left, - minutes + on the right.
    const int bl = ui::line_height(Font::BODY_LARGE);
    value_w_ = std::max(ui::text_width(tessera::format(plugin_->text("minutes"), MAX_LEAD), Font::BODY_LARGE),
                        ui::text_width(plugin_->text("off"), Font::BODY_LARGE)) + ui::px(8);
    plus_x_ = width_ - key_h_;
    minus_x_ = plus_x_ - value_w_ - key_h_;
    snooze_word_ = edit_label(Font::BODY_LARGE, theme::INK, 0, snooze_y_ + (key_h_ - bl) / 2, std::max(1, minus_x_ - gap_), bl);
    ui::set_text(snooze_word_, plugin_->text("snooze_label"));
    lv_obj_set_style_text_align(snooze_word_, LV_TEXT_ALIGN_LEFT, 0);
    minus_ = round_key(minus_x_, snooze_y_, ICON_MINUS, &minus_icon_);
    plus_ = round_key(plus_x_, snooze_y_, ICON_PLUS, &plus_icon_);
    snooze_value_ = edit_label(Font::BODY_LARGE, theme::INK, minus_x_ + key_h_, snooze_y_ + (key_h_ - bl) / 2, value_w_, bl);
    lv_obj_set_style_text_align(snooze_value_, LV_TEXT_ALIGN_CENTER, 0);

    // What it does: its words on the left, what its actions are, and > to the actions view.
    action_word_ = edit_label(Font::BODY_LARGE, theme::INK, 0, action_y_ + (key_h_ - bl) / 2, 1, bl);
    ui::set_text(action_word_, plugin_->text("actions"));
    lv_obj_set_style_text_align(action_word_, LV_TEXT_ALIGN_LEFT, 0);
    const int aw = ui::text_width(plugin_->text("actions"), Font::BODY_LARGE) + ui::px(2);
    lv_obj_set_width(action_word_, aw);
    choice_x_ = aw + gap_;
    right_ = round_key(width_ - key_h_, action_y_, ICON_RIGHT, &right_icon_);
    const int vw = std::max(1, width_ - key_h_ - gap_ - choice_x_);
    action_value_ = edit_label(Font::BODY_LARGE, theme::INK, choice_x_, action_y_ + (key_h_ - bl) / 2, vw, bl);
    lv_obj_set_style_text_align(action_value_, LV_TEXT_ALIGN_RIGHT, 0);

    // Delete (or Cancel for a new alarm) and Save.
    const int bw = (width_ - gap_) / 2;
    left_button_ = edit_block(theme::RAISED, 0, buttons_y_, bw, key_h_);
    left_button_word_ = key_word(left_button_, Font::BODY_LARGE, theme::INK);
    place_key(left_button_, left_button_word_, 0, buttons_y_, bw, key_h_);
    save_ = edit_block(theme::ACCENT, bw + gap_, buttons_y_, width_ - bw - gap_, key_h_);
    save_word_ = key_word(save_, Font::BODY_LARGE, theme::ON_ACCENT);
    place_key(save_, save_word_, bw + gap_, buttons_y_, width_ - bw - gap_, key_h_);
    ui::set_text(save_word_, plugin_->text("save"));
  }

  // The actions view: a line that says whose actions they are, a row each, and Done.
  void make_actions() {
    acting_ = true;   // the parts below belong to this view
    acts_ = plugin_->has_sound() ? ACTS : SOUND;
    const int small = ui::px(4), bl = ui::line_height(Font::BODY_LARGE), bh = ui::line_height(Font::BODY);
    act_h_ = std::max(bl + ui::px(4), std::min(key_h_, (height_ - bh - small - gap_ * acts_) / (acts_ + 1)));
    act_head_ = edit_label(Font::BODY, theme::MUTED, 0, 0, width_, bh);
    static const char *const WORDS[ACTS] = {"before", "start_early", "at_ring", "on_stop", "sound"};
    int ww = 0;
    for (int i = 0; i < acts_; ++i)
      ww = std::max(ww, ui::text_width(plugin_->text(WORDS[i]), Font::BODY_LARGE) + ui::px(2));
    act_x_ = ww + gap_;
    const int right = width_ - act_h_, minus = right - value_w_ - act_h_;
    for (int i = 0; i < acts_; ++i) {
      const int y = bh + small + i * (act_h_ + gap_);
      act_y_[i] = y;
      act_word_[i] = edit_label(Font::BODY_LARGE, theme::INK, 0, y + (act_h_ - bl) / 2, ww, bl);
      ui::set_text(act_word_[i], plugin_->text(WORDS[i]));
      lv_obj_set_style_text_align(act_word_[i], LV_TEXT_ALIGN_LEFT, 0);
      const bool lead = i == LEAD;
      const int left = lead ? minus : act_x_;
      act_l_[i] = round_key(left, y, lead ? ICON_MINUS : ICON_LEFT, &act_l_icon_[i], act_h_);
      act_r_[i] = round_key(right, y, lead ? ICON_PLUS : ICON_RIGHT, &act_r_icon_[i], act_h_);
      act_value_[i] = edit_label(Font::BODY_LARGE, theme::INK, left + act_h_, y + (act_h_ - bl) / 2,
                                 std::max(1, right - left - act_h_), bl);
    }
    done_y_ = bh + small + acts_ * (act_h_ + gap_);
    done_ = edit_block(theme::ACCENT, 0, done_y_, width_, act_h_);
    done_word_ = key_word(done_, Font::BODY_LARGE, theme::ON_ACCENT);
    place_key(done_, done_word_, 0, done_y_, width_, act_h_);
    ui::set_text(done_word_, plugin_->text("done"));
    acting_ = false;
  }

  lv_obj_t *edit_label(Font font, theme::Role role, int x, int y, int w, int h) {
    lv_obj_t *label = ui::label(parent_, font, role);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_size(label, std::max(1, w), std::max(1, h));
    lv_obj_set_pos(label, x, y);
    keep(label);
    return label;
  }
  lv_obj_t *edit_block(theme::Role role, int x, int y, int w, int h) {
    lv_obj_t *block = ui::block(parent_, role);
    lv_obj_set_size(block, std::max(1, w), std::max(1, h));
    lv_obj_set_pos(block, x, y);
    keep(block);
    return block;
  }
  void keep(lv_obj_t *part) {
    if (acting_) act_parts_[act_count_++] = part;
    else edit_parts_[edit_count_++] = part;
  }
  lv_obj_t *round_key(int x, int y, uint32_t icon, lv_obj_t **word, int size = 0) {
    if (!size) size = key_h_;
    lv_obj_t *key = edit_block(theme::RAISED, x, y, size, size);
    lv_obj_set_style_radius(key, LV_RADIUS_CIRCLE, 0);
    *word = key_word(key, Font::ICON_SMALL, theme::INK);
    lv_obj_set_width(*word, size);
    lv_obj_center(*word);
    ui::set_text(*word, ui::icon(icon));
    return key;
  }

  void edit(int slot) {
    slot_edit_ = slot;
    if (slot >= 0) {
      draft_ = plugin_->alarm(slot);
    } else {
      draft_ = Alarm();
      draft_.used = true;
      for (int i = 0; i < MAX_TARGETS; ++i)   // a new alarm starts with the first action at its ring
        if (plugin_->target(i).entity[0]) { pick(draft_.target, i); break; }
      if (plugin_->has_sound()) draft_.sound = 1;   // and, with a speaker, the first tone
    }
    for (int r = 0; r < rows_; ++r)
      for (lv_obj_t *part : {line_[r], time_[r], sub_[r], track_[r], knob_[r]}) shown(part, false);
    shown(prev_, false);
    shown(next_, false);
    shown(page_word_, false);
    show_edit();
  }

  void show_edit() {
    view_ = EDIT;
    for (lv_obj_t *part : act_parts_)
      if (part) shown(part, false);
    for (lv_obj_t *part : edit_parts_)
      if (part) shown(part, true);
    paint_edit();
  }

  void show_actions() {
    view_ = ACTIONS;
    for (lv_obj_t *part : edit_parts_)
      if (part) shown(part, false);
    for (lv_obj_t *part : act_parts_)
      if (part) shown(part, true);
    paint_actions();
  }

  // An action of the draft: Before, At ring or On stop.
  char *field(int row) { return row == BEFORE ? draft_.before : row == RING ? draft_.target : draft_.after; }

  void pick(char *to, int target) { copy(to, 64, target < 0 ? "" : plugin_->target(target).entity); }

  // A tone's name: "Beeps", "Chime", "Gentle"; None for 0.
  std::string tone_word(int tone) const {
    if (tone < 1 || tone > TONES) return plugin_->text("none");
    char key[8];
    snprintf(key, sizeof(key), "tone_%d", tone);
    return plugin_->text(key);
  }

  // The choices of an action: none, the targets the tile offers, and the alarm's own when the tile offers it no more.
  int choices(int *list) const {
    int n = 0;
    list[n++] = -1;
    for (int i = 0; i < MAX_TARGETS; ++i)
      if (plugin_->target(i).entity[0]) list[n++] = i;
    return n;
  }
  int chosen(const char *entity, const int *list, int n) const {
    for (int i = 1; i < n; ++i)
      if (!strcmp(plugin_->target(list[i]).entity, entity)) return i;
    return entity[0] ? -1 : 0;   // -1: a target the tile no longer offers, kept until another is chosen
  }

  // What the Actions row says: None, the one action's name, or how many there are.
  std::string summary() const {
    if (!plugin_->fits(draft_)) return plugin_->text("too_long");
    int n = 0;
    const char *one = "";
    for (const char *entity : {draft_.before, draft_.target, draft_.after})
      if (entity[0]) ++n, one = entity;
    if (!n) return plugin_->text("none");
    if (n == 1) return plugin_->target_name(one);
    return tessera::format(plugin_->text("n_actions"), n);
  }

  void paint_edit() {
    const bool pm = draft_.hour >= 12;
    const std::string hh = plugin_->hour_text(draft_.hour, h24_);
    char tens[2] = {static_cast<char>('0' + draft_.minute / 10), 0}, ones[2] = {static_cast<char>('0' + draft_.minute % 10), 0};
    ui::set_text(digit_[0], hh);
    ui::set_text(digit_[1], tens);
    ui::set_text(digit_[2], ones);
    for (int i = 0; i < 3; ++i) {
      ui::set_color(digit_[i], theme::INK);
      ui::set_color(up_[i], theme::MUTED);
      ui::set_color(down_[i], theme::MUTED);
    }
    for (auto *dot : colon_) fill(dot, theme::INK);
    if (half_key_) {
      ui::set_text(half_word_, plugin_->half_text(draft_.hour));
      fill(half_key_, pm ? theme::ACCENT : theme::RAISED);
      ui::set_color(half_word_, pm ? theme::ON_ACCENT : theme::INK);
    }
    ui::set_text(repeat_, plugin_->text("repeat") + std::string(" · ") + plugin_->repeat_text(draft_.days));
    ui::set_color(repeat_, theme::MUTED);
    for (int i = 0; i < 7; ++i) {
      const bool on = draft_.days & (1 << (WEEK[i] - 1));
      fill(chip_[i], on ? theme::ACCENT : theme::RAISED);
      ui::set_color(chip_word_[i], on ? theme::ON_ACCENT : theme::INK);
    }
    ui::set_text(snooze_value_, tessera::format(plugin_->text("minutes"), draft_.snooze));
    for (lv_obj_t *label : {snooze_word_, snooze_value_, action_word_, action_value_, minus_icon_, plus_icon_, right_icon_})
      ui::set_color(label, theme::INK);
    for (lv_obj_t *key : {minus_, plus_, right_}) fill(key, theme::RAISED);
    ui::set_text(action_value_, summary());
    ui::set_text(left_button_word_, plugin_->text(slot_edit_ >= 0 ? "delete" : "cancel"));
    fill(left_button_, theme::RAISED);
    ui::set_color(left_button_word_, theme::INK);
    // An alarm whose line would not fit its slot cannot be saved: Save stands muted until an action is taken away.
    const bool fits = plugin_->fits(draft_);
    fill(save_, fits ? theme::ACCENT : theme::RAISED);
    ui::set_color(save_word_, fits ? theme::ON_ACCENT : theme::MUTED);
  }

  void paint_actions() {
    ui::set_text(act_head_, plugin_->text("actions") + std::string(" · ") +
                                plugin_->time_text(draft_.hour, draft_.minute, h24_));
    ui::set_color(act_head_, theme::MUTED);
    for (int i = 0; i < acts_; ++i) {
      // Without a Before action there is nothing to start early: its minutes stand muted, at Off.
      const bool live = i != LEAD || draft_.before[0];
      if (i == LEAD) {
        const int lead = draft_.before[0] ? draft_.lead : 0;
        ui::set_text(act_value_[i], lead ? tessera::format(plugin_->text("minutes"), lead) : plugin_->text("off"));
      } else if (i == SOUND) {
        ui::set_text(act_value_[i], tone_word(draft_.sound));
      } else {
        const char *entity = field(i);
        ui::set_text(act_value_[i], entity[0] ? plugin_->target_name(entity) : plugin_->text("none"));
      }
      for (lv_obj_t *label : {act_word_[i], act_value_[i], act_l_icon_[i], act_r_icon_[i]})
        ui::set_color(label, live ? theme::INK : theme::MUTED);
      fill(act_l_[i], theme::RAISED);
      fill(act_r_[i], theme::RAISED);
    }
    fill(done_, theme::ACCENT);
    ui::set_color(done_word_, theme::ON_ACCENT);
  }

  void tap_actions(tessera::Point p) {
    if (p.y >= done_y_ && p.y < done_y_ + act_h_) {
      show_edit();
      return;
    }
    for (int i = 0; i < acts_; ++i) {
      if (p.y < act_y_[i] || p.y >= act_y_[i] + act_h_) continue;
      if (i == SOUND) {
        if (p.x < act_x_) return;
        const int step = p.x < (act_x_ + width_) / 2 ? -1 : 1;
        draft_.sound = static_cast<uint8_t>((draft_.sound + step + TONES + 1) % (TONES + 1));
        plugin_->preview_tone(draft_.sound);   // hear what was chosen
      } else if (i == LEAD) {
        if (!draft_.before[0]) return;
        const int right = width_ - act_h_, minus = right - value_w_ - act_h_;
        if (p.x >= right - gap_) draft_.lead = std::min(MAX_LEAD, (draft_.lead / LEAD_STEP + 1) * LEAD_STEP);
        else if (p.x >= minus - gap_ && p.x < minus + act_h_ + gap_)
          draft_.lead = std::max(LEAD_STEP, (draft_.lead + LEAD_STEP - 1) / LEAD_STEP * LEAD_STEP - LEAD_STEP);
        else return;
      } else {
        if (p.x < act_x_) return;
        char *entity = field(i);
        int list[MAX_TARGETS + 1];
        const int n = choices(list), at = chosen(entity, list, n);
        const int step = p.x < (act_x_ + width_) / 2 ? -1 : 1;
        const int to = at < 0 ? 0 : (at + step + n) % n;
        pick(entity, list[to]);
        // A Before action gets 10 minutes to start with, and never fewer than 5: without one the minutes say Off.
        if (i == BEFORE && entity[0] && !draft_.lead) draft_.lead = 2 * LEAD_STEP;
      }
      paint_actions();
      return;
    }
  }

  void tap_edit(tessera::Point p) {
    if (p.y >= time_y_ && p.y < time_y_ + time_h_) {
      if (half_key_ && p.x >= half_x_ - gap_) {
        draft_.hour = (draft_.hour + 12) % 24;
      } else {
        const int step = p.y < time_y_ + time_h_ / 2 ? 1 : -1;
        const int split1 = colon_x_, split2 = (col_x_[1] + col_w_[1] + col_x_[2]) / 2;
        if (p.x < split1) {
          if (h24_) draft_.hour = (draft_.hour + step + 24) % 24;
          else draft_.hour = (draft_.hour / 12) * 12 + (draft_.hour % 12 + step + 12) % 12;
        } else if (p.x < split2) {
          draft_.minute = ((draft_.minute / 10 + step + 6) % 6) * 10 + draft_.minute % 10;
        } else {
          draft_.minute = (draft_.minute / 10) * 10 + (draft_.minute % 10 + step + 10) % 10;
        }
      }
    } else if (p.y >= chips_y_ - ui::px(4) && p.y < chips_y_ + key_h_ + ui::px(4)) {
      const int i = std::max(0, std::min(6, (p.x - chips_x_ + chip_gap_ / 2) / (chip_w_ + chip_gap_)));
      draft_.days ^= 1 << (WEEK[i] - 1);
    } else if (p.y >= snooze_y_ && p.y < snooze_y_ + key_h_) {
      if (p.x >= plus_x_ - gap_) draft_.snooze = std::min(MAX_SNOOZE, draft_.snooze + 1);
      else if (p.x >= minus_x_ - gap_ && p.x < minus_x_ + key_h_ + gap_) draft_.snooze = std::max(MIN_SNOOZE, draft_.snooze - 1);
    } else if (p.y >= action_y_ && p.y < action_y_ + key_h_) {
      show_actions();
      return;
    } else if (p.y >= buttons_y_ && p.y < buttons_y_ + key_h_) {
      if (p.x < width_ / 2) {
        if (slot_edit_ >= 0) plugin_->remove(slot_edit_);
      } else {
        if (!plugin_->fits(draft_)) return;
        save();
      }
      show_list();
      return;
    } else {
      return;
    }
    paint_edit();
  }

  void save() {
    const int slot = slot_edit_ >= 0 ? slot_edit_ : plugin_->free_slot();
    if (slot < 0) return;
    draft_.used = true;
    draft_.on = true;   // a changed alarm is meant to ring
    if (!draft_.before[0]) draft_.lead = 0;   // nothing to start early
    if (plugin_->helper()[0] || !draft_.helper[0]) copy(draft_.helper, sizeof(draft_.helper), plugin_->helper());
    plugin_->save(slot, draft_);
  }

  Rise *plugin_;
  lv_obj_t *parent_{};
  int width_ = 0, height_ = 0;
  bool h24_ = false;
  View view_ = LIST;

  // The list.
  int row_h_ = 0, rows_ = 0, switch_w_ = 0, switch_h_ = 0, per_ = 1, pages_ = 1, page_ = 0;
  Row row_[MAX_ROWS]{};
  int slot_[MAX_ROWS]{};
  lv_obj_t *line_[MAX_ROWS]{}, *time_[MAX_ROWS]{}, *sub_[MAX_ROWS]{}, *track_[MAX_ROWS]{}, *knob_[MAX_ROWS]{};
  lv_obj_t *prev_{}, *next_{}, *page_word_{};

  // One alarm.
  Alarm draft_;
  int slot_edit_ = -1;
  Font digits_ = Font::DIGITS;
  int gap_ = 0, key_h_ = 0, time_h_ = 0, time_y_ = 0, repeat_y_ = 0, chips_y_ = 0, snooze_y_ = 0, action_y_ = 0,
      buttons_y_ = 0;
  int col_x_[3]{}, col_w_[3]{}, colon_x_ = 0, half_x_ = 0, half_y_ = 0, half_w_ = 0, half_h_ = 0;
  int chips_x_ = 0, chip_w_ = 0, chip_gap_ = 0, value_w_ = 0, minus_x_ = 0, plus_x_ = 0, choice_x_ = 0;
  lv_obj_t *up_[3]{}, *digit_[3]{}, *down_[3]{}, *colon_[2]{}, *half_key_{}, *half_word_{};
  lv_obj_t *repeat_{}, *chip_[7]{}, *chip_word_[7]{};
  lv_obj_t *snooze_word_{}, *minus_{}, *minus_icon_{}, *plus_{}, *plus_icon_{}, *snooze_value_{};
  lv_obj_t *action_word_{}, *right_{}, *right_icon_{}, *action_value_{};
  lv_obj_t *left_button_{}, *left_button_word_{}, *save_{}, *save_word_{};
  lv_obj_t *edit_parts_[48]{};
  int edit_count_ = 0;

  // Its actions.
  int act_h_ = 0, act_x_ = 0, act_y_[ACTS]{}, done_y_ = 0, acts_ = SOUND;
  lv_obj_t *act_head_{}, *act_word_[ACTS]{}, *act_value_[ACTS]{}, *act_l_[ACTS]{}, *act_l_icon_[ACTS]{}, *act_r_[ACTS]{},
      *act_r_icon_[ACTS]{}, *done_{}, *done_word_{};
  lv_obj_t *act_parts_[32]{};
  int act_count_ = 0;
  bool acting_ = false;
};

// ======================================================================================================================
// The popup: the alarm that goes off, with Snooze and Stop.
// ======================================================================================================================
class RingPopup : public tessera::Popup {
 public:
  explicit RingPopup(Rise *plugin) : plugin_(plugin) {}

  void open(const tessera::PopupContext &c) override {
    width_ = c.width;
    const int gap = ui::px(10), key = c.key;
    const Alarm &a = plugin_->ringing();
    icon_ = ui::label(c.parent, Font::ICON, theme::ACCENT);
    lv_obj_set_size(icon_, key, std::max(key, ui::line_height(Font::ICON)));
    lv_obj_set_style_text_align(icon_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(icon_, 0, (key - ui::line_height(Font::ICON)) / 2);
    ui::set_text(icon_, ui::icon(ICON_ALARM));
    ui::animate(icon_, tessera::Motion::PULSE, 1600);
    ticks_ = 0;
    // The title row: the alarm's name, then its time ("Wake up · 5:00 AM"). The name is cut with dots when the row is
    // short, the time never: it is the part that says which alarm this is.
    const std::string name = a.name[0] ? a.name : plugin_->text("alarm");
    const std::string when =
        tessera::fill(plugin_->text("ring_when"), "time", plugin_->time_text(a.hour, a.minute, plugin_->h24()));
    const int row = std::max(1, c.width - key - gap - c.corner), space = ui::px(6), y = (key - ui::line_height(Font::TITLE)) / 2;
    const int when_w = std::min(row, ui::text_width(when, Font::TITLE) + ui::px(2));
    const int name_w = std::min(ui::text_width(name, Font::TITLE) + ui::px(2), row - when_w - space);
    title_ = ui::label(c.parent, Font::TITLE, theme::INK);
    when_ = ui::label(c.parent, Font::TITLE, theme::MUTED);
    shown(title_, name_w >= ui::px(16));
    lv_obj_set_pos(title_, key + gap, y);
    lv_obj_set_width(title_, std::max(1, name_w));
    ui::set_text(title_, name);
    lv_obj_set_pos(when_, key + gap + (name_w >= ui::px(16) ? name_w + space : 0), y);
    lv_obj_set_width(when_, when_w);
    ui::set_text(when_, when);
    // The big digits: the time now, as a clock by the bed shows it.
    time_ = ui::label(c.parent, Font::VALUE, theme::INK);
    lv_obj_set_style_text_align(time_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(time_, c.width);
    lv_obj_set_pos(time_, 0, key + gap);
    shown_minute_ = -1;
    paint_now(tessera::epoch());
    keys_y_ = key + gap + ui::line_height(Font::VALUE) + gap;
    key_h_ = std::max(ui::mm(11), ui::line_height(Font::BODY_LARGE) + ui::px(16));
    const int w = (c.width - gap) / 2;
    snooze_ = ui::block(c.parent, theme::KEY);
    snooze_word_ = key_word(snooze_, Font::BODY_LARGE, theme::INK);
    place_key(snooze_, snooze_word_, 0, keys_y_, w, key_h_);
    ui::set_text(snooze_word_, plugin_->text("snooze"));
    stop_ = ui::block(c.parent, theme::ACCENT);
    stop_word_ = key_word(stop_, Font::BODY_LARGE, theme::ON_ACCENT);
    place_key(stop_, stop_word_, w + gap, keys_y_, c.width - w - gap, key_h_);
    ui::set_text(stop_word_, plugin_->text("stop"));
  }

  void on_theme() override {
    ui::set_color(icon_, theme::ACCENT);
    ui::set_color(title_, theme::INK);
    ui::set_color(when_, theme::MUTED);
    ui::set_color(time_, theme::INK);
    fill(snooze_, theme::KEY);
    ui::set_color(snooze_word_, theme::INK);
    fill(stop_, theme::ACCENT);
    ui::set_color(stop_word_, theme::ON_ACCENT);
  }

  void on_tick(uint32_t epoch) override {
    if (++ticks_ == PULSE_SECONDS) ui::still(icon_);
    paint_now(epoch);
  }

  // Stop only on its own key; a touch anywhere else on the popup snoozes (a sleepy hand that finds the glass).
  void on_tap() override {
    const tessera::Point p = tessera::tap_point();
    const bool on_keys = p.y >= keys_y_ && p.y < keys_y_ + key_h_;
    if (on_keys && p.x >= width_ / 2) plugin_->stop();   // both close the popup
    else plugin_->snooze();
  }

  void on_dismiss() override { plugin_->popup_dismissed(); }

 private:
  // The digits change once a minute; every other tick is one compare. Without a clock yet (nothing rings then) they
  // show the alarm's own time.
  void paint_now(uint32_t epoch) {
    int hour = plugin_->ringing().hour, minute = plugin_->ringing().minute;
    if (epoch) {
      const tessera::LocalTime t = tessera::local_time(epoch);
      hour = t.hour;
      minute = t.minute;
    }
    if (hour * 60 + minute == shown_minute_) return;
    shown_minute_ = hour * 60 + minute;
    ui::set_text(time_, plugin_->time_text(hour, minute, plugin_->h24()));
  }

  Rise *plugin_;
  int width_ = 0, keys_y_ = 0, key_h_ = 0, ticks_ = 0, shown_minute_ = -1;
  lv_obj_t *icon_{}, *title_{}, *when_{}, *time_{}, *snooze_{}, *snooze_word_{}, *stop_{}, *stop_word_{};
};

// ======================================================================================================================
// The plugin.
// ======================================================================================================================
void Rise::setup() {
  known_ = new Known();
  add_tile("alarm", [this]() { return new AlarmTile(this); });
  add_card("alarms", [this]() { return new AlarmsCard(this); });
  add_bar_item("next", [this]() { return bar(); });
  kept_ = global_preferences->make_preference<KeptRing>(KEPT_KEY);
  publish("idle");
  count_snoozes(0);
}

// ---- The slots ----

Alarm Rise::alarm(int slot) const {
  Alarm a;
  if (slot < 0 || slot >= slot_count_ || !slots_[slot]) return a;
  const std::string &line = slots_[slot]->state;
  if (line.empty()) return a;
  std::string part[11];
  int n = 0;
  size_t start = 0;
  while (n < 11) {
    const size_t bar = line.find('|', start);
    part[n++] = line.substr(start, bar == std::string::npos ? std::string::npos : bar - start);
    if (bar == std::string::npos) break;
    start = bar + 1;
  }
  if (n < 4 || part[1].size() != 4) return a;
  const int hhmm = atoi(part[1].c_str());
  if (hhmm / 100 > 23 || hhmm % 100 > 59) return a;
  a.on = part[0] == "1";
  a.hour = hhmm / 100;
  a.minute = hhmm % 100;
  a.days = atoi(part[2].c_str()) & EVERY_DAY;
  a.snooze = std::max(MIN_SNOOZE, std::min(MAX_SNOOZE, atoi(part[3].c_str())));
  if (n > 4) expand(a.target, sizeof(a.target), part[4]);
  if (n > 5) copy(a.name, sizeof(a.name), part[5].c_str());
  if (n > 6) expand(a.helper, sizeof(a.helper), part[6]);
  if (n > 7) a.lead = std::max(0, std::min(MAX_LEAD, atoi(part[7].c_str())));   // 0.1.x lines have none: 0
  if (n > 8) expand(a.before, sizeof(a.before), part[8]);
  if (n > 9) expand(a.after, sizeof(a.after), part[9]);
  if (n > 10) a.sound = std::max(0, std::min(TONES, atoi(part[10].c_str())));   // 0.5.0 and older: no tone
  // The name it shows: its At ring action's, else its Before's, else its On stop's, as the tile's options name them.
  for (const char *entity : {a.target, a.before, a.after}) {
    if (!entity[0]) continue;
    const char *name = target_name(entity);
    if (name != entity) copy(a.name, sizeof(a.name), name);
    break;
  }
  a.used = true;
  return a;
}

// The slot line of an alarm; its length (more than 255 does not fit).
static int line_of(const Alarm &a, char *line, size_t size) {
  char ring[64], helper[64], before[64], after[64];
  shorten(ring, sizeof(ring), a.target);
  shorten(helper, sizeof(helper), a.helper);
  shorten(before, sizeof(before), a.before);
  shorten(after, sizeof(after), a.after);
  // The tone only when it has one: a line without stays as 0.5.0 wrote it.
  char sound[4] = "";
  if (a.sound) snprintf(sound, sizeof(sound), "|%d", a.sound);
  return snprintf(line, size, "%d|%02d%02d|%d|%d|%s||%s|%d|%s|%s%s", a.on ? 1 : 0, a.hour, a.minute, a.days, a.snooze,
                  ring, helper, a.before[0] ? a.lead : 0, before, after, sound);
}

bool Rise::fits(const Alarm &a) const {
  char line[320];
  return line_of(a, line, sizeof(line)) <= 255;
}

void Rise::save(int slot, const Alarm &a) {
  if (slot < 0 || slot >= slot_count_ || !slots_[slot]) return;
  char line[320];
  if (line_of(a, line, sizeof(line)) > 255) return;   // the editor does not offer Save for one that does not fit
  auto call = slots_[slot]->make_call();
  call.set_value(line);
  call.perform();
  late_check_ = true;   // saved or turned on inside its Before minutes: its Before action may start late
  tessera::refresh();
}

void Rise::remove(int slot) {
  if (slot < 0 || slot >= slot_count_ || !slots_[slot]) return;
  auto call = slots_[slot]->make_call();
  call.set_value("");
  call.perform();
  tessera::refresh();
}

int Rise::count() const {
  int n = 0;
  for (int s = 0; s < slot_count_; ++s) n += alarm(s).used ? 1 : 0;
  return n;
}

int Rise::free_slot() const {
  for (int s = 0; s < slot_count_; ++s)
    if (!alarm(s).used) return s;
  return -1;
}

int Rise::next(uint32_t now, int *days, Alarm *out) const {
  if (!now) return -1;
  const tessera::LocalTime t = tessera::local_time(now);
  const int minute_now = t.hour * 60 + t.minute;
  int best = INT_MAX, slot = -1;
  for (int s = 0; s < slot_count_; ++s) {
    const Alarm a = alarm(s);
    if (!a.used || !a.on) continue;
    for (int d = 0; d <= 7; ++d) {
      const int weekday = (t.weekday - 1 + d) % 7;   // 0 Sunday
      if (a.days && !(a.days & (1 << weekday))) continue;
      const int delta = d * 1440 + a.hour * 60 + a.minute - minute_now;
      if (delta <= 0) continue;
      if (delta < best) {
        best = delta, slot = s;
        if (days) *days = d;
        if (out) *out = a;
      }
      break;
    }
  }
  return slot;
}

#ifdef USE_HOST
// The bench (tools/preview.py, store_image.py) runs on the computer, never on a screen, and its slots start empty. With
// none kept it gets three alarms for its pictures, on the entities of preview.yaml. A screen never builds this.
void Rise::sample() {
  sampled_ = true;
  if (count()) return;
  Alarm a;
  a.used = true;
  a.hour = 6, a.minute = 30, a.days = WEEKDAYS, a.lead = 20;
  copy(a.before, sizeof(a.before), "automation.bedroom_sunrise");
  copy(a.target, sizeof(a.target), "script.wake_up_music");
  copy(a.after, sizeof(a.after), "script.morning_lights");
  save(0, a);
  a.hour = 8, a.minute = 0, a.days = WEEKENDS, a.lead = 0;
  a.before[0] = a.after[0] = 0;
  save(1, a);
  a.on = false, a.hour = 5, a.minute = 45, a.days = 0;
  save(2, a);
}
#endif

// ---- Ringing ----

void Rise::on_interval(uint32_t now_ms) {
  now_ms_ = now_ms;
  quiet_close_ = false;
#ifdef USE_HOST
  if (!sampled_) sample();
#endif
  // The actions queued by start_target(): the wait begins at this interval, and then the status has been sent.
  if (!start_armed_) {
    for (auto &entity : known_->start) {
      if (entity[0]) { start_armed_ = true; start_ms_ = now_ms; break; }
    }
  } else if (now_ms - start_ms_ >= START_AFTER_MS) {
    bool held = false;
    for (auto &entity : known_->start) {
      if (!entity[0]) continue;
      if (call_start(entity)) entity[0] = 0;
      else held = true;
    }
    // Not sent: no Home Assistant yet (a ring that went on at boot). It waits and goes once the screen is connected.
    if (held) start_ms_ = now_ms;
    else start_armed_ = false;
  }
  if (known_->off[0] && tessera::action("input_boolean.turn_off", known_->off)) known_->off[0] = 0;
  const uint32_t now = tessera::epoch();
  if (!now || now == last_second_) return;
  last_second_ = now;
  if (!resumed_) resume(now);   // the first second with a clock: the ring a restart broke off goes on
  if (now >= enable_at_) {   // the automations whose run was stopped work again
    for (auto &entity : known_->enable) {
      if (entity[0] && tessera::action("automation.turn_on", entity)) entity[0] = 0;   // else again next second
    }
  }
  if (ring_ == Ring::LEADING) {
    // The person changed its slot in the list (turned off, deleted, another time): this ring is cancelled.
    const Alarm a = alarm(ring_slot_);
    if (!a.used || !a.on || a.hour != known_->ringing.hour || a.minute != known_->ringing.minute) stop();
    else if (now >= ring_at_) fire(now);   // its Before action runs on: it rings now
  }
  if (ring_ == Ring::SNOOZED && now >= snooze_until_) fire(now);
  if (ring_ == Ring::RINGING) {
    // Counted on millis(), so a clock that is set or corrected while it rings changes nothing.
    if (now_ms - rang_ms_ >= RING_SECONDS * 1000u) stop();
    else sound_interval();
    // Closed by a person: it comes back after a minute. Closed by standby: it waits for a touch to wake the screen
    // (on_standby), so the popup and standby never wake and dim the glass in turn for the whole hour.
    if (ring_ == Ring::RINGING && !dimmed_ && !tessera::popup_shown(this) && now_ms - popup_ms_ >= POPUP_AGAIN * 1000u)
      show_popup(now);
  }
  if (late_check_) {
    late_check_ = false;
    late_before(now);
  }
  const uint32_t minute = now / 60;
  if (minute == last_minute_) return;
  last_minute_ = minute;
  check(now);
  late_before(now);
}

// Whether an alarm rings at the local time `t`: its hour and minute, on a day it repeats on (or any day, once).
static bool rings_at(const Alarm &a, const tessera::LocalTime &t) {
  if (a.hour != t.hour || a.minute != t.minute) return false;
  return !a.days || (a.days & (1 << (t.weekday - 1)));
}

// Once a minute: an alarm of this minute rings (a once-alarm is then off), or an alarm with a Before action whose
// minute is `lead` minutes away starts that action now. The alarm's own day counts, so a 0:10 Monday alarm with 40
// minutes starts on Sunday at 23:30. A ring beats an early start in the same minute; the first slot wins among each.
void Rise::check(uint32_t now) {
  const tessera::LocalTime t = tessera::local_time(now);
  int lead_slot = -1;
  Alarm lead;
  for (int s = 0; s < slot_count_; ++s) {
    Alarm a = alarm(s);
    if (!a.used || !a.on) continue;
    if (rings_at(a, t)) {
      if (s == ring_slot_ && ring_ != Ring::IDLE && a.hour == known_->ringing.hour && a.minute == known_->ringing.minute)
        continue;   // the one that led in: on_interval made it ring a moment ago
      if (!a.days) {
        a.on = false;
        save(s, a);
      }
      begin(s, a, now);
      return;
    }
    if (lead_slot < 0 && a.lead && a.before[0] && rings_at(a, tessera::local_time(now + a.lead * 60u)))
      lead_slot = s, lead = a;
  }
  if (lead_slot >= 0) lead_in(lead_slot, lead, now, lead.lead);
}

void Rise::begin(int slot, const Alarm &a, uint32_t now) {
  if (ring_ != Ring::IDLE) stop();   // another alarm takes over
  known_->ringing = a;
  ring_slot_ = slot;
  count_snoozes(0);
  fire(now);
}

// The Before phase: its Before action starts now, quietly (no popup), and it rings `minutes` from now, at its own
// minute (its `lead`, or fewer when it starts late). A once-alarm stays on until it rings.
void Rise::lead_in(int slot, const Alarm &a, uint32_t now, int minutes) {
  if (ring_ != Ring::IDLE) stop();   // another alarm takes over
  known_->ringing = a;
  ring_slot_ = slot;
  ring_ = Ring::LEADING;
  ring_at_ = (now / 60 + minutes) * 60;
  count_snoozes(0);
  publish("waking");   // before the action starts: an automation that reads the status sees "waking"
  before_ran_ = true;
  start_target(a.before);
  remember();
  tessera::refresh();
}

// A Before phase that was missed: the alarm was saved or turned on inside its Before minutes, or the screen had no
// clock in the minute it was due. It starts now when a minute or more is left before the alarm (else it just rings),
// never while another alarm is under way, and not again for a ring that was stopped in its Before phase.
void Rise::late_before(uint32_t now) {
  if (cancelled_slot_ >= 0 && now >= cancelled_at_) cancelled_slot_ = -1;
  if (ring_ != Ring::IDLE) return;
  const tessera::LocalTime t = tessera::local_time(now);
  const int minute_now = t.hour * 60 + t.minute;
  for (int s = 0; s < slot_count_; ++s) {
    const Alarm a = alarm(s);
    if (!a.used || !a.on || !a.lead || !a.before[0]) continue;
    const int left = (a.hour * 60 + a.minute - minute_now + 1440) % 1440;
    if (left < 2 || left >= a.lead) continue;   // its own Before minute is check()'s
    const uint32_t at = (now / 60 + left) * 60;
    if (!rings_at(a, tessera::local_time(at))) continue;   // not on that day
    if (s == cancelled_slot_ && at == cancelled_at_) continue;
    lead_in(s, a, now, left);
    return;
  }
}

// The alarm goes off, the first time, after its Before phase or after a snooze: the status first, so an automation
// that reads it when it starts sees "ringing"; then its At ring action starts (the Before action runs on); the popup.
void Rise::fire(uint32_t now) {
  const Alarm &a = known_->ringing;
  const Ring was = ring_;
  ring_ = Ring::RINGING;
  rang_ms_ = now_ms_;
  snooze_until_ = 0;
  ring_at_ = 0;
  rang_at_ = now;
  publish("ringing");
  if (was == Ring::SNOOZED) helper_off(a.helper);
  if (was == Ring::LEADING) turn_off_once();   // it rang: a once-alarm is done
  start_target(a.target);
  quieted_ = false;
  sound_start(a.sound);   // the tone, after a snooze from its first step again
  remember();
  show_popup(now);
  tessera::refresh();
}

// ESPHome sends an action call at once but holds a state back to send it with others (the API's batch delay, 100 ms),
// so an action called now would start before Home Assistant sees the status published just before it. It is queued
// and started by on_interval 500-750 ms later (START_AFTER_MS); ending it before then (Stop at once) takes it out of the queue.
void Rise::start_target(const char *entity) {
  if (!entity || !entity[0] || kind_of(entity) == Kind::NONE) return;
  char (*slot)[64] = nullptr;
  for (auto &queued : known_->start) {
    if (!strcmp(queued, entity)) return;   // already waiting
    if (!queued[0] && !slot) slot = &queued;
  }
  if (!slot) {   // full (never with three): start the oldest now to make room
    call_start(known_->start[0]);
    slot = &known_->start[0];
  }
  copy(*slot, sizeof(*slot), entity);
  start_armed_ = false;   // a new status goes with it: the wait begins again
}

// False when it could not be sent yet (not connected to Home Assistant): it stays queued.
bool Rise::call_start(const char *entity) {
  switch (kind_of(entity)) {
    case Kind::AUTOMATION: return tessera::action("automation.trigger", entity);
    case Kind::SCRIPT: return tessera::action("script.turn_on", entity);
    case Kind::HELPER: return tessera::action("input_boolean.turn_on", entity);
    default: return true;
  }
}

// A once-alarm that led in turns itself off when it rings or is stopped (one that rang straight away is off already).
void Rise::turn_off_once() {
  if (known_->ringing.days) return;
  Alarm a = alarm(ring_slot_);
  if (!a.used || !a.on || a.days || a.hour != known_->ringing.hour || a.minute != known_->ringing.minute) return;
  a.on = false;
  save(ring_slot_, a);
}

// What an action does stops: the automation's run (it is turned on again a moment later), the script, the helper.
void Rise::end_target(const char *entity) {
  for (auto &queued : known_->start) {   // not started yet: it never starts
    if (queued[0] && !strcmp(queued, entity)) { queued[0] = 0; return; }
  }
  switch (kind_of(entity)) {
    case Kind::AUTOMATION: {
      JsonDocument fields;
      fields["stop_actions"] = true;
      tessera::action("automation.turn_off", entity, fields.as<JsonVariantConst>());
      // Up to two wait to be turned on again (Before and At ring); the same one once.
      char (*slot)[64] = nullptr;
      for (auto &waiting : known_->enable) {
        if (!strcmp(waiting, entity)) { slot = &waiting; break; }
        if (!waiting[0] && !slot) slot = &waiting;
      }
      if (slot) copy(*slot, sizeof(*slot), entity);
      enable_at_ = tessera::epoch() + ENABLE_AFTER;
      break;
    }
    case Kind::SCRIPT: tessera::action("script.turn_off", entity); break;
    case Kind::HELPER: tessera::action("input_boolean.turn_off", entity); break;
    default: break;
  }
}

// The alarm ends: Stop (in its Before phase too), or the hour it rings for ran out. Its Before action (when it ran) and
// its At ring action stop; then, with the status idle, its On stop action starts.
void Rise::stop() {
  if (ring_ == Ring::IDLE) return;
  sound_end();
  const Alarm &a = known_->ringing;
  if (before_ran_) end_target(a.before);
  if (ring_ == Ring::RINGING) end_target(a.target);   // snoozed: it stopped at the snooze
  if (ring_ == Ring::LEADING) {   // cancelled before it rang: a once-alarm is done too, and no late Before for it
    turn_off_once();
    cancelled_slot_ = ring_slot_;
    cancelled_at_ = ring_at_;
  } else {
    helper_off(a.helper);
  }
  ring_ = Ring::IDLE;
  ring_slot_ = -1;
  snooze_until_ = 0;
  ring_at_ = 0;
  before_ran_ = false;
  remember();
  tessera::close_popup(this);
  publish("idle");   // Alarm snoozes keeps its count, for the On stop action: the next alarm sets it to 0
  start_target(a.after);
  tessera::refresh();
}

void Rise::snooze() {
  if (ring_ != Ring::RINGING) return;
  sound_end();   // a touch beside Stop comes here too (0.4.0); it starts again when the snooze ends
  const Alarm &a = known_->ringing;
  end_target(a.target);   // the Before action runs on
  if (a.helper[0]) tessera::action("input_boolean.turn_on", a.helper);
  known_->off[0] = 0;   // on again: an off still waiting would undo it
  ring_ = Ring::SNOOZED;
  snooze_until_ = tessera::epoch() + a.snooze * 60u;
  count_snoozes(snoozes_ + 1);
  remember();
  tessera::close_popup(this);
  publish("snoozed");
  tessera::refresh();
}

// ---- A ring that survives a restart ----

// Keeps the ring that is under way in flash, at once (a power cut a moment later still finds it).
void Rise::remember() {
  KeptRing k;
  const Alarm &a = known_->ringing;
  switch (ring_) {
    case Ring::LEADING: k.state = Kept::LEADING, k.at = ring_at_; break;
    case Ring::RINGING: k.state = Kept::RINGING, k.at = rang_at_; break;
    case Ring::SNOOZED: k.state = Kept::SNOOZED, k.at = snooze_until_; break;
    default:
      if (cancelled_slot_ >= 0 && cancelled_at_ > tessera::epoch()) k.state = Kept::CANCELLED, k.at = cancelled_at_;
      break;
  }
  if (k.state != Kept::NONE) {
    k.slot = static_cast<int8_t>(k.state == Kept::CANCELLED ? cancelled_slot_ : ring_slot_);
    k.hour = a.hour, k.minute = a.minute;
    k.snoozes = snoozes_;
    k.before_ran = before_ran_ ? 1 : 0;
  }
  kept_.save(&k);
  global_preferences->sync();
}

// After a restart, at the first second with a clock: the ring that was under way goes on where it was. Its actions are
// not started again (Before and At ring may still run in Home Assistant); a Before phase whose minute passed rings now,
// a snooze that ended rings now. A ring whose alarm was changed or deleted, or that was due an hour or more ago (the
// hour it rings for), ends quietly: no On stop action hours late.
void Rise::resume(uint32_t now) {
  resumed_ = true;
  KeptRing k;
  if (!kept_.load(&k) || k.version != 1 || k.state == Kept::NONE) return;
  const Alarm a = alarm(k.slot);
  const bool same = a.used && a.hour == k.hour && a.minute == k.minute;
  if (k.state == Kept::CANCELLED) {
    if (same && k.at > now) cancelled_slot_ = k.slot, cancelled_at_ = k.at;
    return;
  }
  if (!same || (k.state == Kept::LEADING && !a.on) || now >= k.at + RING_SECONDS) {
    if (same && k.state == Kept::SNOOZED) helper_off(a.helper);
    remember();   // idle: nothing kept
    return;
  }
  known_->ringing = a;
  ring_slot_ = k.slot;
  before_ran_ = k.before_ran;
  count_snoozes(k.snoozes);
  switch (k.state) {
    case Kept::LEADING:   // on_interval rings it at its minute, at once if that passed
      ring_ = Ring::LEADING;
      ring_at_ = k.at;
      publish("waking");
      break;
    case Kept::RINGING:   // the hour it rings for counts from when it went off
      ring_ = Ring::RINGING;
      rang_at_ = k.at;
      rang_ms_ = now_ms_ - (now - k.at) * 1000u;
      publish("ringing");
      quieted_ = false;
      sound_start(a.sound);   // the volume is not kept: from its first step again
      show_popup(now);
      break;
    default:              // snoozed: on_interval rings it when the snooze ends, at once if it has
      ring_ = Ring::SNOOZED;
      snooze_until_ = k.at;
      publish("snoozed");
      break;
  }
  tessera::refresh();
}

// The snooze helper goes off. Not sent (no Home Assistant yet, a ring that went on at boot): on_interval sends it once
// the screen is connected.
void Rise::helper_off(const char *entity) {
  if (!entity || !entity[0]) return;
  if (tessera::action("input_boolean.turn_off", entity)) known_->off[0] = 0;
  else copy(known_->off, sizeof(known_->off), entity);
}

void Rise::count_snoozes(uint8_t n) {
  snoozes_ = n;
  if (snoozes_sensor_ && snoozes_sensor_->state != n) snoozes_sensor_->publish_state(n);
}

// Standby closes the popup. While it rings, the screen woken by a touch shows it again at once: Snooze and Stop first.
void Rise::on_standby(bool dark) {
  dimmed_ = dark;
  if (dark) quiet_close_ = true;
  if (!dark && ring_ == Ring::RINGING && !tessera::popup_shown(this)) show_popup(tessera::epoch());
}

// Tessera tells a popup only that it went: the plugin's own calls just before say when it was not a finger. Another
// plugin's popup mid-ring would count as a touch too (rare; Tessera gives no reason).
void Rise::popup_dismissed() {
  if (quiet_close_) return;
  snooze();   // only while it rings
}

void Rise::show_popup(uint32_t) {
  popup_ms_ = now_ms_;
  if (popup_ && !popup_->state) return;
  tessera::show_popup(this, [this]() { return new RingPopup(this); });
}

void Rise::publish(const char *status) {
  if (status_ && status_->state != status) status_->publish_state(status);
}

// ---- The alarm tones ----

// The ringing alarm's tone starts, looping (loop()), with the speaker raised to the first step. Nothing on a screen
// without the part, or for an alarm without a tone.
void Rise::sound_start(int tone) {
  if (!has_sound_ || tone < 1 || tone > TONES) return;
  tone_ = static_cast<uint8_t>(tone);
  step_ = 0;
  sound_ms_ = now_ms_;
  tessera::audio::raise_volume(this, VOLUME_FIRST);
#ifdef USE_SPEAKER
  sounds_.stop();
  sounds_.add(tones_[tone - 1], TONE_SPAN_MS[tone - 1]);   // the tone, then its gap
#endif
}

// Every way out of a ring comes here first: Stop, Snooze (a touch too), the hour running out, another alarm taking over,
// an update. Restoring a volume that was never raised changes nothing, so this is safe to call at any time.
void Rise::sound_end() {
  if (!tone_) return;
  tone_ = 0;
#ifdef USE_SPEAKER
  sounds_.stop();
#endif
  tessera::audio::restore_volume(this);
}

// Each second while it rings, on millis(): the volume's next step, quiet after QUIET_SECONDS of ringing, and a tone for an
// alarm without one whose At ring action is still waiting to reach Home Assistant.
void Rise::sound_interval() {
  if (!has_sound_) return;
  const Alarm &a = known_->ringing;
  if (tone_) {
    if (now_ms_ - rang_ms_ >= QUIET_SECONDS * 1000u) {
      sound_end();
      quieted_ = true;
      return;
    }
    const uint32_t steps = (now_ms_ - sound_ms_) / (STEP_SECONDS * 1000u);
    const float top = (VOLUME_TOP - VOLUME_FIRST) / VOLUME_STEP;
    if (steps > step_ && step_ < top) {
      step_ = static_cast<uint8_t>(std::min<uint32_t>(steps, static_cast<uint32_t>(top + 0.5f)));
      tessera::audio::raise_volume(this, std::min(VOLUME_TOP, VOLUME_FIRST + VOLUME_STEP * step_));
    }
    return;
  }
  if (quieted_ || a.sound || !a.target[0] || now_ms_ - rang_ms_ < FALLBACK_SECONDS * 1000u) return;
  for (auto &queued : known_->start) {
    if (queued[0] && !strcmp(queued, a.target)) {   // not sent yet: Home Assistant is away
      sound_start(1);
      return;
    }
  }
}

void Rise::preview_tone(int tone) {
  if (!has_sound_ || tone_ || tone < 1 || tone > TONES) return;
#ifdef USE_SPEAKER
  sounds_.play(tones_[tone - 1]);
#endif
}

#ifdef USE_SPEAKER
// The tone plays again each time it ends, followed by its gap; a sound the speaker dropped (a microphone that listens
// on a board whose speaker shares its bus) starts again the same way. A preview plays once (tone_ is 0 then).
void Rise::loop() {
  sounds_.loop();
  if (tone_ && !sounds_.playing()) sounds_.add(tones_[tone_ - 1], TONE_SPAN_MS[tone_ - 1]);
}
#endif

// ---- What the tiles offer ----

void Rise::learn_target(int index, const char *entity, const char *name) {
  if (index < 0 || index >= MAX_TARGETS) return;
  Target &t = known_->targets[index];
  const bool same = !strcmp(t.entity, entity ? entity : "");
  copy(t.entity, sizeof(t.entity), entity);
  if (name && name[0]) copy(t.name, sizeof(t.name), name);
  else if (!same) t.name[0] = 0;
}

void Rise::learn_helper(const char *entity) { copy(known_->helper, sizeof(known_->helper), entity); }

const char *Rise::target_name(const char *entity) const {
  if (!entity || !entity[0]) return "";
  for (const Target &t : known_->targets)
    if (t.name[0] && !strcmp(t.entity, entity)) return t.name;
  return entity;
}

// ---- Words ----

bool Rise::clock24(const char *choice) const {
  if (!strcmp(choice, "24")) return true;
  if (!strcmp(choice, "12")) return false;
  // The screen's own setting: how it writes one o'clock in the afternoon.
  const uint32_t now = tessera::epoch();
  if (!now) return false;
  const tessera::LocalTime t = tessera::local_time(now);
  const uint32_t afternoon = now + static_cast<uint32_t>((13 - t.hour + 24) % 24) * 3600u;
  return tessera::clock_text(afternoon).rfind("13", 0) == 0;
}

std::string Rise::hour_text(int hour, bool h24) const {
  char b[4];
  if (h24) snprintf(b, sizeof(b), "%02d", hour);
  else snprintf(b, sizeof(b), "%d", hour % 12 ? hour % 12 : 12);
  return b;
}

const char *Rise::half_text(int hour) const { return text(hour < 12 ? "am" : "pm"); }

std::string Rise::time_text(int hour, int minute, bool h24) const {
  char b[8];
  snprintf(b, sizeof(b), ":%02d", minute);
  std::string s = hour_text(hour, h24) + b;
  if (!h24) s += std::string(" ") + half_text(hour);
  return s;
}

std::string Rise::repeat_text(uint8_t days) const {
  days &= EVERY_DAY;
  if (!days) return text("once");
  if (days == EVERY_DAY) return text("every_day");
  if (days == WEEKDAYS) return text("weekdays");
  if (days == WEEKENDS) return text("weekends");
  char key[12];
  if (!(days & (days - 1))) {   // one day: every week on that day
    for (int w = 1; w <= 7; ++w)
      if (days & (1 << (w - 1))) snprintf(key, sizeof(key), "day_%d", w);
    return tessera::fill(text("every"), "day", text(key));
  }
  std::string list;
  for (int w : WEEK) {
    if (!(days & (1 << (w - 1)))) continue;
    snprintf(key, sizeof(key), "short_%d", w);
    if (!list.empty()) list += ", ";
    list += text(key);
  }
  return list;
}

std::string Rise::day_text(int days_ahead, uint32_t now) const {
  if (days_ahead == 0) return text("today");
  if (days_ahead == 1) return text("tomorrow");
  char key[12];
  snprintf(key, sizeof(key), "day_%d", (tessera::local_time(now).weekday - 1 + days_ahead) % 7 + 1);
  return text(key);
}

// ---- The top bar and the settings page ----

tessera::BarItem Rise::bar() const {
  tessera::BarItem item;
  const uint32_t now = tessera::epoch();
  if (ring_ == Ring::RINGING) {
    item.shown = true, item.icon = ICON_ALARM, item.tone = tessera::Tone::ALERT;
    item.text = time_text(known_->ringing.hour, known_->ringing.minute, h24());
  } else if (ring_ == Ring::LEADING) {
    item.shown = true, item.icon = ICON_ALARM, item.tone = tessera::Tone::BUSY;
    item.text = time_text(known_->ringing.hour, known_->ringing.minute, h24());
  } else if (ring_ == Ring::SNOOZED) {
    const tessera::LocalTime t = tessera::local_time(snooze_until_);
    item.shown = true, item.icon = ICON_SNOOZE, item.tone = tessera::Tone::BUSY;
    item.text = time_text(t.hour, t.minute, h24());
  } else {
    // The next alarm, when it rings within a day.
    Alarm a;
    int days = 0;
    if (next(now, &days, &a) < 0 || days > 1) return item;
    const tessera::LocalTime t = tessera::local_time(now);
    if (days * 1440 + a.hour * 60 + a.minute - (t.hour * 60 + t.minute) > 24 * 60) return item;
    item.shown = true, item.icon = ICON_ALARM;
    item.text = time_text(a.hour, a.minute, h24());
  }
  return item;
}

bool Rise::settings(tessera::SettingsPage &page) {
  page.title = text("title");
  page.icon = "\U000F0020";
  page.card(text("alarms"), "\U000F0020", "alarms");
  page.toggle(text("show_popup"), [this]() { return !popup_ || popup_->state; },
              [this](bool on) {
                if (popup_) on ? popup_->turn_on() : popup_->turn_off();
              });
  page.action(text("stop_alarm"), "\U000F0156", [this]() { stop(); }, nullptr,
              [this]() -> std::string {
                return ring_ == Ring::RINGING ? text("ringing")
                       : ring_ == Ring::SNOOZED ? text("snoozed")
                       : ring_ == Ring::LEADING ? text("waking")
                                                : "";
              })
      .active([this]() { return ring_ != Ring::IDLE; });
  page.info(text("next_alarm"), [this]() -> std::string {
    Alarm a;
    int days = 0;
    const uint32_t now = tessera::epoch();
    if (next(now, &days, &a) < 0) return text("none");
    return day_text(days, now) + " " + time_text(a.hour, a.minute, h24());
  });
  return true;
}

}  // namespace esphome::rise
