#pragma once

// Listening and link-test tool for Purmo / LVI / Radson / Finimetal 868 MHz
// devices (TempCo RF Control / Deco-Delta remotes and their receivers).
//
// It only listens, decodes and lists what it hears. Two tests transmit, and
// only while "Autoriser l'émission" is on (always off after a restart):
// - poll: sends a "report now" (19 00) to a receiver, as the remote it is
//   paired to, and waits for an answer;
// - replay: sends again, unchanged, the last frame heard from the remote to the
//   receiver, and watches for an answer.

#include <mutex>
#include <string>
#include <vector>

#include "esphome/core/component.h"
#include "esphome/core/preferences.h"
#include "esphome/components/button/button.h"
#include "esphome/components/cc1101/cc1101.h"
#include "esphome/components/select/select.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/switch/switch.h"
#include "esphome/components/text/text.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/time/real_time_clock.h"

#include "tempco_frames.h"
#include "tempco_home.h"

namespace esphome {
namespace tempco_probe {

class TempcoProbe;

// Radio settings to try when nothing is heard with the E3's.
struct Preset {
  const char *name;
  float freq_hz;
  float symbol_rate;
  float deviation_hz;
};

class ProbeSelect : public select::Select {
 public:
  void set_probe(TempcoProbe *p) { this->probe_ = p; }

 protected:
  void control(size_t index) override;
  TempcoProbe *probe_{nullptr};
};

class ProbeCrcSwitch : public switch_::Switch {
 public:
  void set_probe(TempcoProbe *p) { this->probe_ = p; }

 protected:
  void write_state(bool state) override;
  TempcoProbe *probe_{nullptr};
};

class ProbeTxSwitch : public switch_::Switch {
 public:
  void set_probe(TempcoProbe *p) { this->probe_ = p; }

 protected:
  void write_state(bool state) override;
  TempcoProbe *probe_{nullptr};
};

class ProbeIdText : public text::Text {
 public:
  void set_probe(TempcoProbe *p) { this->probe_ = p; }

 protected:
  void control(const std::string &value) override;
  TempcoProbe *probe_{nullptr};
};

enum ButtonKind : uint8_t { BUTTON_POLL = 0, BUTTON_REPLAY = 1, BUTTON_TAKE_LINK = 2, BUTTON_SUMMARY = 3 };

class ProbeButton : public button::Button {
 public:
  void set_probe(TempcoProbe *p, ButtonKind kind) {
    this->probe_ = p;
    this->kind_ = kind;
  }

 protected:
  void press_action() override;
  TempcoProbe *probe_{nullptr};
  ButtonKind kind_{BUTTON_POLL};
};

class TempcoProbe : public Component, public cc1101::CC1101Listener {
 public:
  void set_radio(cc1101::CC1101Component *r) { this->radio_ = r; }
  void set_devices_sensor(text_sensor::TextSensor *s) { this->devices_sensor_ = s; }
  void set_last_frame_sensor(text_sensor::TextSensor *s) { this->last_frame_sensor_ = s; }
  void set_result_sensor(text_sensor::TextSensor *s) { this->result_sensor_ = s; }
  void set_valid_sensor(sensor::Sensor *s) { this->valid_sensor_ = s; }
  void set_other_sensor(sensor::Sensor *s) { this->other_sensor_ = s; }
  void set_preset_select(ProbeSelect *s) { this->preset_select_ = s; }
  void set_crc_switch(ProbeCrcSwitch *s) { this->crc_switch_ = s; }
  void set_tx_switch(ProbeTxSwitch *s) { this->tx_switch_ = s; }
  void set_emitter_text(ProbeIdText *t) { this->emitter_text_ = t; }
  void set_target_text(ProbeIdText *t) { this->target_text_ = t; }

  void setup() override;
  void dump_config() override;
  void on_shutdown() override;
  float get_setup_priority() const override { return setup_priority::DATA; }
  void set_time(time::RealTimeClock *t) { this->time_ = t; }
  void on_packet(const std::vector<uint8_t> &packet, float freq_offset, float rssi, uint8_t lqi) override;

  static const std::vector<Preset> &presets();
  void apply_preset(size_t index);
  void set_crc_filter(bool on);
  void on_tx_switch(bool on);
  void start_poll();
  void start_replay();
  // Sends the setpoint and mode as a remote's report (8d), built from the last
  // report heard (same emitter/receiver if possible), twice like a remote.
  void start_command(float setpoint_c, uint8_t mode);
  // Piloting (Accueil): the module, as the receivers' remote (its d0 ID), sends
  // the setpoint and mode to a room's receiver, or to every room. Queued, each
  // sent twice 0.5 s apart, 1.5 s between rooms. Returns an error, or "".
  // setpoint_c < 0: the room's temperature for that mode (Plus › Pièces rules);
  // otherwise it becomes the room's temperature for that mode, after the rules.
  std::string room_command(size_t room, uint8_t mode, float setpoint_c = -1.0f);
  std::string house_command(uint8_t mode);
  // Boost (mode 04 at the room's maximum, with its timer) for `minutes`, then
  // back to the mode before; minutes <= 0 stops it.
  std::string room_boost(size_t room, int minutes);
  // Test: one report with a made-up room temperature (does the radiator
  // regulate on the temperature its master sends?).
  std::string test_room_temp(size_t room, float temp_c);
  // Asks the room's radiator for its state.
  std::string room_poll(size_t room);
  // The radiator's functions and the probe correction (Configurer la pièce).
  void set_room_caps(size_t room, bool window, bool power, float offset_c);
  size_t room_count() const { return this->rooms_.n; }
  // The ID the Deco/Delta receivers know the module by (d0 + the last 3 bytes).
  uint32_t remote_id() const { return 0xd0000000 | (this->ctrl_id_ & 0x00ffffff); }
  void take_latest_link();
  void log_summary();
  void on_id_text(ProbeIdText *t, const std::string &value);

  // --- For the web app (web thread: under mutex(); actions: main loop only).
  std::recursive_mutex &mutex() { return this->mu_; }
  std::string json_state();
  std::string json_frames(uint32_t after);
  std::string json_history(int room, uint32_t hours);
  void set_ids(const std::string &emitter, const std::string &target);
  bool set_device_name(uint32_t id, const std::string &name);
  bool save_room(int index, const std::string &name, uint16_t watts, uint32_t rx, uint32_t tx);
  bool delete_room(size_t index);
  void set_title(const std::string &title);
  void set_sample_interval(uint16_t minutes);
  void set_crc(bool on);
  void set_tx(bool on);
  void select_preset(size_t index);
  // Pairing like the remotes: calls for 2 min, accepts the first join request.
  void start_pairing();
  void cancel_pairing(const char *why);
  uint32_t controller_id() const { return this->ctrl_id_; }
  void set_version(const char *v) { this->version_ = v; }

  // Security and Home Assistant (MQTT), saved on the module.
  bool auth_set() const { return this->auth_.pass[0] != 0; }
  const char *auth_user() const { return "admin"; }
  const char *auth_pass() const { return this->auth_.pass; }
  bool set_web_password(const std::string &pass);
  bool save_mqtt(bool enabled, const std::string &host, uint16_t port, const std::string &user, const std::string &pass,
                 bool keep_pass);
  void set_cold_threshold(float c);
  // Minutes between the reports keeping each radiator's link alive (0: never).
  void set_keepalive_min(uint8_t m);
  // Advanced settings of a room: maximum temperature (°C), power limit (55, 70,
  // 100 %), open-window detection. Sent at once to the radiator. "" or an error.
  std::string set_room_opts(size_t room, float max_c, int power, bool window);
  // Home page: rooms order ("2,0,1"), hidden rooms (bit i), elements shown
  // (bit 0 summary, 1 house mode, 2 alerts).
  void set_layout(const std::string &order, uint16_t hidden, uint8_t elems);
  void save_history_now();

 protected:
  enum TestKind : uint8_t { TEST_NONE = 0, TEST_POLL = 1, TEST_REPLAY = 2, TEST_COMMAND = 3 };

  bool prepare_test_(const char *what, uint32_t &from, uint32_t &to);
  void send_(const std::vector<uint8_t> &frame);
  void test_tick_();
  void finish_test_(const std::string &msg, bool ok);
  void set_result_(const std::string &msg);
  void publish_counts_();
  void sample_tick_();
  void pairing_tick_();
  void finish_pairing_(bool confirmed);
  // Right after pairing: the room's report (or a poll), like the remote.
  void after_pairing_(uint32_t rx);
  void mqtt_tick_();
  void load_history_();
  uint32_t epoch_min_();
  RoomAlert alert_of_(size_t i, uint32_t now);
  void calibrate_(float foff_hz, bool quick);
  void retune_();
  void save_rooms_();
  void save_names_();
  void save_settings_();
  std::string device_name_(uint32_t id) const;

  struct Settings {
    char title[32]{};
    uint16_t interval_min{10};
    float corr_hz{0};  // frequency correction of this CC1101
    bool corr_ready{false};
    int16_t cold_c10{50};  // "too cold" alert below this (0.1 C)
  };
  struct Auth {
    char pass[33]{};
  };
  struct MqttCfg {
    uint8_t enabled{0};
    char host[64]{};
    uint16_t port{8883};
    char user[33]{};
    char pass[65]{};
  };
  enum PairState : uint8_t { PAIR_NONE = 0, PAIR_BEACON = 1, PAIR_JOINED = 2 };

  cc1101::CC1101Component *radio_{nullptr};
  text_sensor::TextSensor *devices_sensor_{nullptr};
  text_sensor::TextSensor *last_frame_sensor_{nullptr};
  text_sensor::TextSensor *result_sensor_{nullptr};
  sensor::Sensor *valid_sensor_{nullptr};
  sensor::Sensor *other_sensor_{nullptr};
  ProbeSelect *preset_select_{nullptr};
  ProbeCrcSwitch *crc_switch_{nullptr};
  ProbeTxSwitch *tx_switch_{nullptr};
  ProbeIdText *emitter_text_{nullptr};
  ProbeIdText *target_text_{nullptr};

  Registry registry_;
  size_t preset_{0};
  bool counts_dirty_{false};
  uint32_t last_publish_ms_{0};

  TestKind test_{TEST_NONE};
  uint32_t test_from_{0};
  uint32_t test_to_{0};
  uint32_t test_start_ms_{0};
  uint32_t test_last_send_ms_{0};
  uint8_t test_sends_{0};
  std::vector<uint8_t> test_frame_;
  std::vector<uint8_t> last_report_;  // last good 8d heard (with its length byte): command template
  struct QueuedCmd {
    std::vector<uint8_t> frame;
    uint8_t sent{0};
    uint8_t times{2};        // sends (0.5 s apart)
    uint32_t not_before{0};  // millis()
  };
  // Asks a receiver for its state (19), from the module's remote ID.
  void queue_poll_(uint32_t rx, uint32_t delay_ms);
  bool boot_polled_{false};
  std::vector<QueuedCmd> cmd_q_;
  uint32_t cmd_last_ms_{0};
  RoomTemps temps_{};
  ESPPreferenceObject temps_pref_;
  struct HomeLayout {
    uint8_t n{0};
    uint8_t order[12]{};
    uint16_t hidden{0};
    uint8_t elems{7};
  };
  HomeLayout layout_{};
  ESPPreferenceObject layout_pref_;
  RoomOptsStore opts_{};
  ESPPreferenceObject opts_pref_;
  LinkWatch link_[12];
  uint32_t boost_until_ms_[12]{};
  uint8_t boost_prev_[12]{};
  void boost_tick_();
  void queue_order_(size_t room, uint8_t mode, float setpoint_c);
  float shown_c_(size_t i, float raw_c) const;
  uint32_t asked_ms_[12]{};  // last frame sent to the room's radiator (its answers aren't reports)
  // The report for room i, with or without the advanced settings.
  std::vector<uint8_t> report_(size_t i, uint32_t rx, float room_c, float set_c, uint8_t mode, bool ask);
  int16_t max_of_(size_t i) const { return i < 12 ? this->opts_.r[i].max_c10 : 300; }
  uint8_t last_order_[12];     // last mode sent per room (0xff: none since boot)
  uint32_t last_tx_ms_[12]{};  // last report sent per room (orders and keep-alives)
  uint32_t keepalive_ms_{0};
  uint8_t keepalive_min_{20};
  ESPPreferenceObject keepalive_pref_;
  // Like the remote: a report every few minutes, else the receiver signals a lost
  // link (fast blinking, after about an hour).
  void keepalive_tick_();
  void cmd_tick_();
  // A radiator's report keeps the room's temperature for its mode (set on the
  // radiator or by another remote). Hors gel only if ordered (else: open window).
  void sync_temps_(const std::vector<uint8_t> &p);

  std::recursive_mutex mu_;
  FrameRing ring_{400};
  History history_{3000};
  RoomsStore rooms_;
  NamesStore names_;
  Settings settings_;
  ESPPreferenceObject rooms_pref_;
  ESPPreferenceObject names_pref_;
  ESPPreferenceObject settings_pref_;
  Auth auth_;
  MqttCfg mqtt_;
  ESPPreferenceObject auth_pref_;
  ESPPreferenceObject mqtt_pref_;
  time::RealTimeClock *time_{nullptr};
  bool hist_dirty_{false};
  uint32_t last_hist_save_ms_{0};
  bool mqtt_was_connected_{false};
  uint32_t last_mqtt_state_ms_{0};
  uint32_t last_sample_ms_{0};
  std::string result_;
  std::string emitter_;
  std::string target_;
  const char *version_{""};

  uint32_t ctrl_id_{0};
  PairState pair_{PAIR_NONE};
  uint32_t pair_until_ms_{0};
  uint32_t pair_last_beacon_ms_{0};
  uint8_t beacon_n_{1};
  uint32_t pair_rx_{0};
  uint32_t pair_as_{0};  // the ID the device answered (ctrl_id_ or its d0 form)
  uint32_t pair_acc_ms_{0};
  uint32_t pair_join_ms_{0};
  bool pair_polled_{false};
  uint32_t paired_rx_{0};  // the last radiator paired here (for the app)
  float cal_sum_{0};
  uint16_t cal_n_{0};
};

}  // namespace tempco_probe
}  // namespace esphome
