#pragma once
#include <cstdio>
#include <string>
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/text/text.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/smart_display/plugin_api.h"

namespace esphome::rise {

static constexpr int MAX_ALARMS = 6;   // the slots of plugin.yaml
static constexpr int MAX_TARGETS = 6;  // the tile's options action_1 .. action_6
static constexpr int MIN_SNOOZE = 1, MAX_SNOOZE = 60, DEFAULT_SNOOZE = 9;
static constexpr int MAX_LEAD = 90, LEAD_STEP = 5;   // the Before action: minutes before the alarm it starts
static constexpr uint8_t EVERY_DAY = 0x7F, WEEKDAYS = 0x3E, WEEKENDS = 0x41;

// One alarm, as a slot of plugin.yaml keeps it: "on|HHMM|days|snooze|ring|name|helper|lead|before|after" (0.2.0).
// 0.1.x lines end after helper and have no Before or On stop action. The actions and the helper are written with a
// short domain ("a:", "s:", "h:") so four of them fit in 255 characters; both forms are read. The name is no longer
// written: it comes from the tile's options (an old line's name is kept until then).
struct Alarm {
  bool used = false;
  bool on = true;
  uint8_t hour = 7, minute = 0;   // local time, 24 hours
  uint8_t days = 0;               // bit (weekday - 1), weekday 1 Sunday ... 7 Saturday; 0 rings once
  uint8_t snooze = DEFAULT_SNOOZE;
  char target[64] = "";           // At ring: automation.x, script.x or input_boolean.x; "" rings on the screen alone
  char name[49] = "";             // the name it shows: an action's name as Home Assistant has it
  char helper[64] = "";           // an input_boolean turned on while it is snoozed; "" for none
  uint8_t lead = 0;               // the Before action starts this many minutes before it rings (0: no Before phase)
  char before[64] = "";           // Before: starts `lead` minutes early and runs on through the ring
  char after[64] = "";            // On stop: starts when the alarm ends (Stop, or the hour it rings for runs out)
};

// An automation, script or helper the person offered to the alarms in the tile's inspector.
struct Target {
  char entity[64] = "";
  char name[49] = "";
};

// What the plugin knows beyond the slots, in PSRAM (a Plugin itself is made by ESPHome in the chip's own memory).
struct Known : tessera::InPsram {
  Target targets[MAX_TARGETS];
  char helper[64] = "";
  Alarm ringing;                 // the alarm that rings or is snoozed: a copy, so an edit of its slot changes nothing
  char enable[2][64] = {};       // automations to turn on again after their run was stopped (Before and At ring)
  char start[3][64] = {};        // actions to start at the next interval, after the status has reached Home Assistant
  char off[64] = "";             // the snooze helper to turn off once the screen is connected (just after a restart)
};

// LEADING: the early start, its target already runs and it rings at ring_at().
enum class Ring : uint8_t { IDLE, LEADING, RINGING, SNOOZED };

// The ring that is under way, kept in the screen's flash (ESPHome's preferences) so a restart picks it up again. Written
// when the ring changes, never while it runs on. `at`: LEADING when it rings, RINGING when it went off, SNOOZED when the
// snooze ends, CANCELLED when the ring stopped in its Before phase was due (no late Before for it). Version 1.
enum class Kept : uint8_t { NONE, LEADING, RINGING, SNOOZED, CANCELLED };
struct KeptRing {
  uint8_t version = 1;
  Kept state = Kept::NONE;
  int8_t slot = -1;
  uint8_t hour = 0, minute = 0;   // the alarm's time: a slot changed since then is not picked up again
  uint8_t snoozes = 0;
  uint8_t before_ran = 0;
  uint32_t at = 0;
};

class Rise : public Component, public tessera::Plugin {
 public:
  void setup() override;
  float get_setup_priority() const override { return setup_priority::DATA; }
  void on_interval(uint32_t now_ms) override;
  void on_standby(bool dark) override;
  void on_alert() override { quiet_close_ = true; }
  void before_update() override { quiet_close_ = true; }
  bool settings(tessera::SettingsPage &page) override;

  void add_slot(text::Text *slot) {
    if (slot_count_ < MAX_ALARMS) slots_[slot_count_++] = slot;
  }
  void set_popup(switch_::Switch *popup) { popup_ = popup; }
  void set_status(text_sensor::TextSensor *status) { status_ = status; }
  void set_snoozes(sensor::Sensor *snoozes) { snoozes_sensor_ = snoozes; }

  // ---- The alarms ----
  int slots() const { return slot_count_; }
  Alarm alarm(int slot) const;                  // .used false for an empty slot
  void save(int slot, const Alarm &alarm);      // writes the slot (flash, and Home Assistant sees it)
  bool fits(const Alarm &alarm) const;          // whether its line fits in a slot (255 characters)
  void remove(int slot);
  int count() const;                            // slots in use
  int free_slot() const;                        // -1 when every slot is in use
  // The next alarm that rings after `now`: its slot (-1 for none), how many calendar days ahead and the alarm.
  int next(uint32_t now, int *days, Alarm *out) const;

  // ---- Ringing: from a tile, the card, the popup, the settings page or Home Assistant's buttons ----
  void stop();
  void snooze();
  // The popup went by itself: a touch (its close key, beside it) snoozes; standby, an alert or an update does not.
  void popup_dismissed();
  Ring ring() const { return ring_; }
  const Alarm &ringing() const { return known_->ringing; }
  uint32_t snooze_until() const { return snooze_until_; }
  uint32_t ring_at() const { return ring_at_; }   // while LEADING: when it rings

  // ---- What the tiles were given: the targets and the snooze helper of their options ----
  void learn_target(int index, const char *entity, const char *name);
  void learn_helper(const char *entity);
  const Target &target(int index) const { return known_->targets[index]; }
  const char *helper() const { return known_->helper; }
  // An action's name as the tile's options have it, else its entity id; "" for none.
  const char *target_name(const char *entity) const;

  // ---- Words ----
  // Whether a time shows on 24 hours: the tile's option clock ("12", "24"), or the screen's own setting ("screen").
  bool clock24(const char *choice) const;
  std::string hour_text(int hour, bool h24) const;      // "6" or "06"
  std::string time_text(int hour, int minute, bool h24) const;  // "6:30 AM", "06:30"
  const char *half_text(int hour) const;                // "AM" or "PM"
  std::string repeat_text(uint8_t days) const;          // "Once", "Every day", "Weekdays", "Every Monday", "Mon, Wed"
  std::string day_text(int days_ahead, uint32_t now) const;   // "Today", "Tomorrow", "Monday"
  // 12 or 24 hours for the card, the popup and the top bar: the clock option of the tile tapped last (or made first).
  bool h24() const { return clock24(clock_); }
  void set_clock(const char *choice) { snprintf(clock_, sizeof(clock_), "%s", choice ? choice : "screen"); }

 protected:
  void check(uint32_t now);
  void begin(int slot, const Alarm &alarm, uint32_t now);
  void lead_in(int slot, const Alarm &alarm, uint32_t now, int minutes);
  void late_before(uint32_t now);
  void resume(uint32_t now);
  void remember();
  void count_snoozes(uint8_t n);
  void fire(uint32_t now);
  void start_target(const char *entity);   // queued: started by on_interval a moment later
  bool call_start(const char *entity);
  void helper_off(const char *entity);
  void end_target(const char *entity);
  void turn_off_once();
  void show_popup(uint32_t now);
  void publish(const char *status);
  tessera::BarItem bar() const;

  text::Text *slots_[MAX_ALARMS]{};
  int slot_count_ = 0;
  switch_::Switch *popup_{};
  text_sensor::TextSensor *status_{};
  sensor::Sensor *snoozes_sensor_{};
  ESPPreferenceObject kept_;
  bool resumed_ = false;     // the kept ring was looked at, once the clock was set
  bool late_check_ = false;  // an alarm was saved: look for a Before phase to start late at the next second
  uint8_t snoozes_ = 0;      // snoozes of the alarm that rings (or rang last)
  int cancelled_slot_ = -1;  // a ring stopped in its Before phase: no late Before for it until it was due
  uint32_t cancelled_at_ = 0;
  Known *known_{};
  Ring ring_ = Ring::IDLE;
  uint32_t last_second_ = 0, last_minute_ = 0, snooze_until_ = 0, enable_at_ = 0, ring_at_ = 0;
  int ring_slot_ = -1;   // the slot that leads in, rings or is snoozed; -1 for none
  uint32_t now_ms_ = 0, rang_ms_ = 0, popup_ms_ = 0, start_ms_ = 0;
  uint32_t rang_at_ = 0;   // epoch it went off (the last time, after a snooze too): kept, for a restart
  bool start_armed_ = false;   // the queue's wait has begun (start_ms_), at the first interval after it was filled   // millis(): how long it rings, when its popup comes back
  char clock_[8] = "screen";
  bool quiet_close_ = false;   // standby, an alert or an update is closing the popup now: not a touch (to the next interval)
  bool dimmed_ = false;   // the screen is in standby: the popup waits for a touch instead of waking it again
  bool before_ran_ = false;   // the ringing alarm's Before action was started (Stop stops it)
#ifdef USE_HOST
  void sample();          // the bench only: alarms to show in its pictures
  bool sampled_ = false;
#endif
};

}  // namespace esphome::rise
