#include "tempco_probe.h"

#include <cctype>
#include <cmath>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/application.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#ifdef USE_MQTT
#include "esphome/components/mqtt/mqtt_client.h"
#endif
#ifdef USE_ESP32
#include <nvs.h>
#endif

namespace esphome {
namespace tempco_probe {

static const char *const TAG = "tempco_probe";

// A test gives up after this long without an answer from the receiver.
static const uint32_t TEST_MS = 8000;
// Poll: one "report now" a second, like the E3, at most this many.
static const uint8_t POLL_SENDS = 5;
// Summary in the log and on the text sensor at most this often.
static const uint32_t PUBLISH_MS = 5000;
static const uint32_t SUMMARY_LOG_MS = 300000;
// Pairing: the E3 beacons once a second and accepts a join request ~530 ms
// after it (docs/PROTOCOL.md, Pairing).
static const uint32_t PAIRING_MS = 120000;
// The Deco/Delta remote accepts ~90 ms after the join request, and once more
// after the receiver's 01.
static const uint32_t D0_ACCEPT_MS = 80;
// History saved in flash at most this often (and on shutdown).
static const uint32_t HIST_SAVE_MS = 1800000;
// A radiator not heard for this long is "silent" (they report every 2.5-4 min).
static const uint32_t SILENT_MS = 600000;  // 10 min: 3 reports missed
static const uint32_t MQTT_STATE_MS = 60000;

// ---------------------------------------------------------------------------
// Entities

void ProbeSelect::control(size_t index) {
  this->probe_->apply_preset(index);
  this->publish_state(index);
}

void ProbeCrcSwitch::write_state(bool state) {
  this->probe_->set_crc_filter(state);
  this->publish_state(state);
}

void ProbeTxSwitch::write_state(bool state) {
  this->publish_state(state);
  this->probe_->on_tx_switch(state);
}

void ProbeIdText::control(const std::string &value) { this->probe_->on_id_text(this, value); }

static std::string clean_id(const std::string &value) {
  std::string v;
  for (char ch : value)
    if (ch != ' ')
      v += (char) toupper((unsigned char) ch);
  return v;
}

void ProbeButton::press_action() {
  switch (this->kind_) {
    case BUTTON_POLL:
      this->probe_->start_poll();
      break;
    case BUTTON_REPLAY:
      this->probe_->start_replay();
      break;
    case BUTTON_TAKE_LINK:
      this->probe_->take_latest_link();
      break;
    case BUTTON_SUMMARY:
      this->probe_->log_summary();
      break;
  }
}

// ---------------------------------------------------------------------------
// Radio settings

const std::vector<Preset> &TempcoProbe::presets() {
  // The first one is the radiators' (docs/PROTOCOL.md) and the one in the YAML.
  static const std::vector<Preset> P = {
      {"868,35 MHz, 38,4 kBd", 868.35e6f, 38383.0f, 19.04e3f}, {"868,30 MHz, 38,4 kBd", 868.30e6f, 38383.0f, 19.04e3f},
      {"868,35 MHz, 19,2 kBd", 868.35e6f, 19200.0f, 19.04e3f}, {"868,30 MHz, 9,6 kBd", 868.30e6f, 9600.0f, 19.04e3f},
      {"868,30 MHz, 4,8 kBd", 868.30e6f, 4800.0f, 19.04e3f},
  };
  return P;
}

void TempcoProbe::apply_preset(size_t index) {
  if (index >= presets().size())
    return;
  const Preset &p = presets()[index];
  this->preset_ = index;
  this->radio_->set_idle();
  this->radio_->set_symbol_rate(p.symbol_rate);
  this->radio_->set_fsk_deviation(p.deviation_hz);
  this->radio_->set_filter_bandwidth(203e3f);
  this->radio_->set_frequency(p.freq_hz + this->settings_.corr_hz);
  this->radio_->begin_rx();
  ESP_LOGI(TAG, "réglage radio : %s (correction %.1f kHz)", p.name, this->settings_.corr_hz / 1000);
  this->set_result_(std::string("réglage radio : ") + p.name + ". Appuyez sur la télécommande.");
}

void TempcoProbe::set_crc_filter(bool on) {
  this->radio_->set_idle();
  this->radio_->set_crc_enable(on);
  this->radio_->begin_rx();
  ESP_LOGI(TAG, "filtre CRC radio %s", on ? "activé" : "désactivé (trames abîmées visibles)");
}

// ---------------------------------------------------------------------------

void TempcoProbe::setup() {
  this->rooms_pref_ = global_preferences->make_preference<RoomsStore>(fnv1_hash("tempco_rooms"), true);
  this->names_pref_ = global_preferences->make_preference<NamesStore>(fnv1_hash("tempco_names"), true);
  this->temps_pref_ = global_preferences->make_preference<RoomTemps>(fnv1_hash("tempco_temps"), true);
  if (!this->temps_pref_.load(&this->temps_))
    temps_default(this->temps_);
  memset(this->last_order_, 0xff, sizeof(this->last_order_));
  this->layout_pref_ = global_preferences->make_preference<HomeLayout>(fnv1_hash("tempco_layout"), true);
  if (!this->layout_pref_.load(&this->layout_))
    this->layout_ = HomeLayout{};
  this->opts_pref_ = global_preferences->make_preference<RoomOptsStore>(fnv1_hash("tempco_opts2"), true);
  if (!this->opts_pref_.load(&this->opts_))
    this->opts_ = RoomOptsStore{};
  this->keepalive_pref_ = global_preferences->make_preference<uint8_t>(fnv1_hash("tempco_keepalive"), true);
  if (!this->keepalive_pref_.load(&this->keepalive_min_) || this->keepalive_min_ > 60)
    this->keepalive_min_ = 20;
  this->settings_pref_ = global_preferences->make_preference<Settings>(fnv1_hash("tempco_settings"), true);
  if (!this->rooms_pref_.load(&this->rooms_) || this->rooms_.n > MAX_ROOMS)
    this->rooms_ = RoomsStore{};
  if (!this->names_pref_.load(&this->names_) || this->names_.n > MAX_NAMES)
    this->names_ = NamesStore{};
  if (!this->settings_pref_.load(&this->settings_) || this->settings_.interval_min < 1 ||
      this->settings_.interval_min > 30) {
    this->settings_ = Settings{};
    copy_name(this->settings_.title, "Chauffage maison");
  }
  this->auth_pref_ = global_preferences->make_preference<Auth>(fnv1_hash("tempco_auth"), true);
  this->mqtt_pref_ = global_preferences->make_preference<MqttCfg>(fnv1_hash("tempco_mqtt"), true);
  if (!this->auth_pref_.load(&this->auth_))
    this->auth_ = Auth{};
  this->auth_.pass[sizeof(this->auth_.pass) - 1] = 0;
  if (!this->mqtt_pref_.load(&this->mqtt_))
    this->mqtt_ = MqttCfg{};
  this->mqtt_.host[sizeof(this->mqtt_.host) - 1] = 0;
  this->mqtt_.user[sizeof(this->mqtt_.user) - 1] = 0;
  this->mqtt_.pass[sizeof(this->mqtt_.pass) - 1] = 0;
#ifdef USE_MQTT
  if (mqtt::global_mqtt_client != nullptr && this->mqtt_.enabled && this->mqtt_.host[0] != 0) {
    auto *m = mqtt::global_mqtt_client;
    m->set_broker_address(this->mqtt_.host);
    m->set_broker_port(this->mqtt_.port);
    m->set_username(this->mqtt_.user);
    m->set_password(this->mqtt_.pass);
    // After Wi-Fi: the client was set up with enable_on_boot false.
    this->set_timeout(3000, []() { mqtt::global_mqtt_client->enable(); });
    ESP_LOGI(TAG, "MQTT : %s:%u (TLS), utilisateur « %s »", this->mqtt_.host, this->mqtt_.port, this->mqtt_.user);
  }
#endif
  this->load_history_();
  if (!(this->settings_.corr_hz > -200e3f && this->settings_.corr_hz < 200e3f)) {
    this->settings_.corr_hz = 0;
    this->settings_.corr_ready = false;
  }
  this->radio_->register_listener(this);
  uint8_t mac[6];
  get_mac_address_raw(mac);
  this->ctrl_id_ = controller_id_from_mac(mac[4], mac[5]);
  if (this->settings_.corr_ready && this->settings_.corr_hz != 0)
    this->set_timeout(100, [this]() { this->retune_(); });
  if (this->preset_select_ != nullptr)
    this->preset_select_->publish_state((size_t) 0);
  if (this->crc_switch_ != nullptr)
    this->crc_switch_->publish_state(true);
  // Transmission allowed by default (the module pilots the radiators); the
  // choice made in the app is kept across restarts.
  if (this->tx_switch_ != nullptr)
    this->tx_switch_->publish_state(this->tx_switch_->get_initial_state_with_restore_mode().value_or(true));
  this->set_ids("", "");
  if (this->devices_sensor_ != nullptr)
    this->devices_sensor_->publish_state(this->registry_.summary(millis()));
  this->set_result_("en écoute, aucun test lancé");
  this->publish_counts_();
  this->set_interval("tick", 250, [this]() {
    this->test_tick_();
    this->cmd_tick_();
    this->keepalive_tick_();
    this->boost_tick_();
    this->sample_tick_();
    this->pairing_tick_();
    this->mqtt_tick_();
    if (this->hist_dirty_ && millis() - this->last_hist_save_ms_ >= HIST_SAVE_MS)
      this->save_history_now();
    uint32_t now = millis();
    if (this->counts_dirty_ && now - this->last_publish_ms_ >= PUBLISH_MS) {
      this->last_publish_ms_ = now;
      this->counts_dirty_ = false;
      this->publish_counts_();
      if (this->devices_sensor_ != nullptr)
        this->devices_sensor_->publish_state(this->registry_.summary(now));
    }
  });
  this->set_interval("summary", SUMMARY_LOG_MS, [this]() { this->log_summary(); });
}

void TempcoProbe::dump_config() {
  ESP_LOGCONFIG(TAG, "Écoute des radiateurs (tempco_probe)");
  ESP_LOGCONFIG(TAG, "  Réglage radio au démarrage : %s", presets()[0].name);
  ESP_LOGCONFIG(TAG, "  Émission : désactivée au démarrage");
}

void TempcoProbe::on_packet(const std::vector<uint8_t> &packet, float freq_offset, float rssi, uint8_t lqi) {
  std::vector<uint8_t> p;
  p.reserve(packet.size() + 1);
  p.push_back((uint8_t) packet.size());
  p.insert(p.end(), packet.begin(), packet.end());
  uint32_t now = millis();
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  this->registry_.add(p, rssi, freq_offset / 1000.0f, now);
  this->ring_.push(p, now, rssi, freq_offset / 1000.0f);
  this->sync_temps_(p);
  this->counts_dirty_ = true;
  if (is_e3_layout(p) && app_crc_ok(p) && p[10] == 0xdf) {
    uint32_t from = get_u32(p, 1);
    for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
      if (this->rooms_.rooms[i].rx_id != from)
        continue;
      bool was = this->link_[i].lost();
      this->link_[i].report(now, this->asked_ms_[i] != 0 && now - this->asked_ms_[i] < 5000);
      if (this->link_[i].lost() && !was) {
        ESP_LOGW(TAG, "%s : le radiateur signale une liaison perdue, rappel immédiat",
                 std::string(this->rooms_.rooms[i].name, strnlen(this->rooms_.rooms[i].name, NAME_LEN)).c_str());
        this->last_tx_ms_[i] = 0;  // the keep-alive sends at its next pass
      }
    }
  }

  std::string text = describe(p);
  ESP_LOGI(TAG, "%s", text.c_str());
  ESP_LOGD(TAG, "  brut %s | %.0f dBm, lqi %u, écart %.1f kHz", hex_bytes(p).c_str(), rssi, lqi, freq_offset / 1000.0f);
  if (is_e3_layout(p))
    ESP_LOGD(TAG, "  champs %s", tags_text(p).c_str());
  if (this->last_frame_sensor_ != nullptr)
    this->last_frame_sensor_->publish_state(text.size() > 250 ? text.substr(0, 250) : text);

  if (!is_e3_layout(p) || !app_crc_ok(p))
    return;
  uint32_t from = get_u32(p, 1), to = get_u32(p, 6);
  // First exchange between two devices: offer it for the tests.
  if (!is_broadcast(to) && this->emitter_.empty() && this->target_.empty()) {
    this->set_ids(id_text(from), id_text(to));
    ESP_LOGI(TAG, "IDs proposés pour les tests : émetteur %s, récepteur %s", id_text(from).c_str(),
             id_text(to).c_str());
  }
  // Frequency correction from every good E3 frame (offset = signal - tuned).
  this->calibrate_(freq_offset, this->pair_ != PAIR_NONE);
  uint8_t cmd = p[10];
  if (cmd == 0x8d)
    this->last_report_ = p;
  const uint32_t d0_id = 0xd0000000 | (this->ctrl_id_ & 0x00ffffff);
  bool to_us = to == d0_id;
  if (this->pair_ == PAIR_JOINED && this->pair_as_ == d0_id && from == this->pair_rx_ && to == d0_id) {
    // Deco/Delta receivers (one-way): they repeat their request until accepted,
    // then confirm with 01.
    if (cmd == 0x01) {
      // Like the remote: accept once more, then the room's report.
      this->send_(build_accept(d0_id, from));
      uint32_t rx = from;
      this->finish_pairing_(true);
      this->set_timeout("pair_report", 150, [this, rx]() { this->after_pairing_(rx); });
    } else if (cmd == 0x00 && now - this->pair_acc_ms_ > 1000) {
      this->pair_acc_ms_ = now;
      std::vector<uint8_t> acc = build_accept(d0_id, from);
      this->set_timeout("accept", D0_ACCEPT_MS, [this, acc]() { this->send_(acc); });
    }
  } else if (this->pair_ == PAIR_BEACON && cmd == 0x00 && to == d0_id && from != d0_id) {
    // Join request: accept it like the remote, ~80 ms later.
    this->pair_ = PAIR_JOINED;
    this->pair_rx_ = from;
    this->pair_as_ = to;
    this->pair_join_ms_ = now;
    this->pair_acc_ms_ = now;
    this->pair_polled_ = false;
    std::vector<uint8_t> acc = build_accept(to, from);
    uint32_t delay = D0_ACCEPT_MS;
    this->set_timeout("accept", delay, [this, acc]() { this->send_(acc); });
    this->set_result_("Appairage : " + id_text(from) + " demande à rejoindre, acceptation envoyée…");
    ESP_LOGI(TAG, "appairage : demande de %s, acceptation dans %u ms", id_text(from).c_str(), (unsigned) delay);
  } else if (this->pair_ == PAIR_BEACON && cmd == 0x01 && !to_us && !is_broadcast(from)) {
    ESP_LOGI(TAG, "appairage : %s est passé en mode appairage (ancien contrôleur %s)", id_text(from).c_str(),
             id_text(to).c_str());
    this->set_result_("Appairage : " + id_text(from) + " est en mode appairage (il était lié à " + id_text(to) +
                      "), en attente de sa demande…");
  }
  if (this->test_ != TEST_NONE && from == this->test_to_) {
    char buf[32];
    snprintf(buf, sizeof(buf), " (%u ms, %.0f dBm)", (unsigned) (now - this->test_last_send_ms_), rssi);
    std::string what = this->test_ == TEST_POLL      ? "Interrogation réussie"
                       : this->test_ == TEST_COMMAND ? "Consigne : le récepteur a répondu"
                                                     : "Rejeu : le récepteur a répondu";
    this->finish_test_(what + buf + " : " + text, true);
  }
}

// ---------------------------------------------------------------------------
// Tests

void TempcoProbe::on_tx_switch(bool on) {
  if (on) {
    ESP_LOGW(TAG, "émission autorisée : les tests peuvent émettre");
  } else {
    if (this->test_ != TEST_NONE)
      this->finish_test_("test arrêté : émission désactivée", false);
    if (this->pair_ != PAIR_NONE)
      this->cancel_pairing("émission désactivée");
    ESP_LOGI(TAG, "émission interdite");
  }
}

bool TempcoProbe::prepare_test_(const char *what, uint32_t &from, uint32_t &to) {
  std::string err;
  if (this->tx_switch_ == nullptr || !this->tx_switch_->state)
    err = "activez d'abord « Autoriser l'émission »";
  else if (this->test_ != TEST_NONE || this->pair_ != PAIR_NONE)
    err = "un test ou un appairage est déjà en cours";
  else if (!parse_id(this->emitter_, from))
    err = "ID émetteur invalide (8 caractères hexadécimaux, ex. F14F8B6C)";
  else if (!parse_id(this->target_, to))
    err = "ID récepteur invalide (8 caractères hexadécimaux)";
  if (!err.empty()) {
    ESP_LOGW(TAG, "%s non lancé : %s", what, err.c_str());
    this->set_result_(std::string(what) + " non lancé : " + err);
    return false;
  }
  return true;
}

void TempcoProbe::start_poll() {
  uint32_t from, to;
  if (!this->prepare_test_("Interrogation", from, to))
    return;
  this->test_ = TEST_POLL;
  this->test_from_ = from;
  this->test_to_ = to;
  this->test_frame_ = build_poll(from, to);
  this->test_start_ms_ = millis();
  this->test_sends_ = 0;
  this->test_last_send_ms_ = 0;
  this->set_result_("Interrogation de " + id_text(to) + " en tant que " + id_text(from) + "...");
  ESP_LOGI(TAG, "interrogation de %s en tant que %s", id_text(to).c_str(), id_text(from).c_str());
}

void TempcoProbe::start_replay() {
  uint32_t from, to;
  if (!this->prepare_test_("Rejeu", from, to))
    return;
  const std::vector<uint8_t> *last = this->registry_.last_frame(from, to);
  if (last == nullptr || last->size() < 2) {
    this->set_result_("Rejeu non lancé : aucune trame entendue de " + id_text(from) + " vers " + id_text(to) +
                      ". Utilisez la télécommande d'abord.");
    return;
  }
  this->test_ = TEST_REPLAY;
  this->test_from_ = from;
  this->test_to_ = to;
  // The driver adds the length byte: send without it.
  this->test_frame_.assign(last->begin() + 1, last->end());
  this->test_start_ms_ = millis();
  this->test_sends_ = 0;
  this->test_last_send_ms_ = 0;
  this->set_result_("Rejeu vers " + id_text(to) + " de : " + describe(*last));
  ESP_LOGI(TAG, "rejeu de %s", hex_bytes(*last).c_str());
}

void TempcoProbe::start_command(float setpoint_c, uint8_t mode) {
  uint32_t from, to;
  if (!this->prepare_test_("Envoi de consigne", from, to))
    return;
  if (setpoint_c < 5.0f || setpoint_c > 30.0f || (mode != 0 && mode != 2 && mode != 3)) {
    this->set_result_("Envoi non lancé : consigne entre 5 et 30 °C, mode confort, éco ou hors gel");
    return;
  }
  const std::vector<uint8_t> *tmpl = this->registry_.last_frame(from, to);
  if (tmpl == nullptr || tmpl->size() < 11 || (*tmpl)[10] != 0x8d)
    tmpl = this->last_report_.empty() ? nullptr : &this->last_report_;
  std::vector<uint8_t> out;
  if (tmpl == nullptr || !build_command(*tmpl, from, to, c_to_f10(setpoint_c), mode, out)) {
    this->set_result_("Envoi non lancé : aucun rapport de télécommande entendu pour servir de modèle. "
                      "Changez la consigne sur une télécommande, puis recommencez.");
    return;
  }
  this->test_ = TEST_COMMAND;
  this->test_from_ = from;
  this->test_to_ = to;
  this->test_frame_ = out;
  this->test_start_ms_ = millis();
  this->test_sends_ = 0;
  this->test_last_send_ms_ = 0;
  std::vector<uint8_t> shown = out;
  shown.insert(shown.begin(), (uint8_t) out.size());
  this->set_result_("Envoi en tant que " + id_text(from) + " : " + describe(shown));
  ESP_LOGI(TAG, "consigne : %s", hex_bytes(out).c_str());
}

std::string TempcoProbe::room_command(size_t room, uint8_t mode, float setpoint_c) {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  if (this->tx_switch_ == nullptr || !this->tx_switch_->state)
    return "émission désactivée (Plus › Dépannage › Tests et appairage)";
  if (room >= this->rooms_.n)
    return "pièce inconnue";
  const RoomCfg &r = this->rooms_.rooms[room];
  if (r.rx_id == 0)
    return "pas de radiateur associé à cette pièce";
  if (mode_slot(mode) < 0 || room >= 12)
    return "mode non pris en charge";
  this->boost_until_ms_[room] = 0;  // any other order ends a boost
  if (setpoint_c >= 0.0f && mode != 1) {
    int16_t before = mode_temp(this->temps_, room, mode);
    set_mode_temp(this->temps_, room, mode, (int16_t) lroundf(setpoint_c * 10.0f), this->max_of_(room));
    if (before != mode_temp(this->temps_, room, mode) || mode == 0)
      this->temps_pref_.save(&this->temps_);
  }
  setpoint_c = mode_temp(this->temps_, room, mode) / 10.0f;
  this->queue_order_(room, mode, setpoint_c);
  return "";
}

void TempcoProbe::queue_order_(size_t room, uint8_t mode, float setpoint_c) {
  const RoomCfg &r = this->rooms_.rooms[room];
  float room_c = 20.0f;
  const auto &devs = this->registry_.devices();
  auto rx = devs.find(r.rx_id);
  if (rx != devs.end() && rx->second.has_room)
    room_c = rx->second.room_c;
  this->last_order_[room] = mode;
  this->last_tx_ms_[room] = millis();
  // A newer order for the same receiver replaces one not sent yet.
  for (auto it = this->cmd_q_.begin(); it != this->cmd_q_.end();) {
    if (it->sent == 0 && get_u32(it->frame, 5) == r.rx_id && it->frame.size() > 9)
      it = this->cmd_q_.erase(it);
    else
      ++it;
  }
  QueuedCmd q;
  q.frame = this->report_(room, r.rx_id, room_c, setpoint_c, mode, true);
  this->cmd_q_.push_back(q);
  // Then its state, to confirm at once (it otherwise reports every 3 min).
  this->queue_poll_(r.rx_id, 2000);
  ESP_LOGI(TAG, "pilotage %s : %.1f °C, mode %u", std::string(r.name, strnlen(r.name, NAME_LEN)).c_str(), setpoint_c,
           mode);
}

std::string TempcoProbe::room_boost(size_t room, int minutes) {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  if (room >= this->rooms_.n || room >= 12)
    return "pièce inconnue";
  if (minutes <= 0) {
    // Stop: back to the mode before the boost.
    if (this->last_order_[room] != 0x04)
      return "";
    return this->room_command(room, this->boost_prev_[room]);
  }
  if (minutes > 240)
    return "boost de 4 h au plus";
  if (this->tx_switch_ == nullptr || !this->tx_switch_->state)
    return "émission désactivée (Plus › Dépannage › Tests et appairage)";
  const RoomCfg &r = this->rooms_.rooms[room];
  if (r.rx_id == 0)
    return "pas de radiateur associé à cette pièce";
  if (this->last_order_[room] != 0x04) {
    uint8_t prev = this->last_order_[room];
    if (prev == 0xff) {
      auto rx = this->registry_.devices().find(r.rx_id);
      prev = rx != this->registry_.devices().end() && rx->second.has_setpoint && mode_slot(rx->second.mode) >= 0
                 ? rx->second.mode
                 : 0x00;
    }
    this->boost_prev_[room] = prev;
  }
  this->boost_until_ms_[room] = millis() + (uint32_t) minutes * 60000UL;
  this->queue_order_(room, 0x04, this->max_of_(room) / 10.0f);
  ESP_LOGI(TAG, "boost %s : %d min", std::string(r.name, strnlen(r.name, NAME_LEN)).c_str(), minutes);
  return "";
}

void TempcoProbe::boost_tick_() {
  uint32_t now = millis();
  for (size_t i = 0; i < this->rooms_.n && i < 12; i++)
    if (this->last_order_[i] == 0x04 && this->boost_until_ms_[i] != 0 &&
        (int32_t) (now - this->boost_until_ms_[i]) >= 0) {
      this->boost_until_ms_[i] = 0;
      ESP_LOGI(TAG, "fin du boost, retour au mode %u", this->boost_prev_[i]);
      this->room_command(i, this->boost_prev_[i]);
    }
}

std::string TempcoProbe::room_poll(size_t room) {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  if (room >= this->rooms_.n || this->rooms_.rooms[room].rx_id == 0)
    return "pas de radiateur associé à cette pièce";
  if (this->tx_switch_ == nullptr || !this->tx_switch_->state)
    return "émission désactivée";
  this->queue_poll_(this->rooms_.rooms[room].rx_id, 0);
  return "";
}

std::string TempcoProbe::test_room_temp(size_t room, float temp_c) {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  if (room >= this->rooms_.n || room >= 12)
    return "pièce inconnue";
  if (!(temp_c >= 0.0f && temp_c <= 35.0f))
    return "température entre 0 et 35 °C";
  if (this->tx_switch_ == nullptr || !this->tx_switch_->state)
    return "émission désactivée";
  const RoomCfg &r = this->rooms_.rooms[room];
  if (r.rx_id == 0)
    return "pas de radiateur associé à cette pièce";
  uint8_t mode = this->last_order_[room];
  float set_c;
  auto rx = this->registry_.devices().find(r.rx_id);
  if (mode != 0xff && mode != 0x04) {
    set_c = mode_temp(this->temps_, room, mode) / 10.0f;
  } else if (rx != this->registry_.devices().end() && rx->second.has_setpoint && mode_slot(rx->second.mode) >= 0) {
    mode = rx->second.mode;
    set_c = rx->second.setpoint_c;
  } else {
    return "état du radiateur inconnu : envoyez d'abord un mode";
  }
  QueuedCmd q;
  q.frame = this->report_(room, r.rx_id, temp_c, set_c, mode, true);
  this->cmd_q_.push_back(q);
  this->queue_poll_(r.rx_id, 2000);
  this->set_result_("Test de la sonde : température pièce de " + c_text(temp_c) + " °C envoyée (consigne " +
                    c_text(set_c) +
                    " °C). Regardez si le radiateur se met à chauffer ; le prochain envoi remet la "
                    "vraie température.");
  return "";
}

std::string TempcoProbe::house_command(uint8_t mode) {
  std::string err;
  size_t n = 0;
  for (size_t i = 0; i < this->rooms_.n; i++) {
    if (this->rooms_.rooms[i].rx_id == 0)
      continue;
    err = this->room_command(i, mode);
    if (!err.empty())
      return err;
    n++;
  }
  return n == 0 ? "aucune pièce avec un radiateur" : "";
}

void TempcoProbe::sync_temps_(const std::vector<uint8_t> &p) {
  if (!is_e3_layout(p) || !app_crc_ok(p) || p[10] != 0xdf)
    return;
  Decoded d = decode(p);
  if (!d.has_setpoint || (d.mode != 0 && d.mode != 3 && d.mode != 2))
    return;
  bool changed = false;
  for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
    if (this->rooms_.rooms[i].rx_id != d.from)
      continue;
    if (d.mode == 2 && this->last_order_[i] != 2)
      continue;
    int16_t v = (int16_t) lroundf(d.setpoint_c * 10.0f);
    if (mode_temp(this->temps_, i, d.mode) != v) {
      set_mode_temp(this->temps_, i, d.mode, v, this->max_of_(i));
      changed = true;
    }
  }
  if (changed)
    this->temps_pref_.save(&this->temps_);
}

std::vector<uint8_t> TempcoProbe::report_(size_t i, uint32_t rx, float room_c, float set_c, uint8_t mode, bool ask) {
  const RoomOpts *o = i < 12 ? &this->opts_.r[i] : nullptr;
  bool boost = mode == 0x04;
  if (o == nullptr || (o->caps == 0 && !boost))
    return build_report(this->remote_id(), rx, c_to_f10(room_c), c_to_f10(set_c), mode, ask);
  int left = -1;
  if (boost) {
    uint32_t now = millis();
    left =
        (int32_t) (this->boost_until_ms_[i] - now) > 0 ? (int) ((this->boost_until_ms_[i] - now + 59999) / 60000) : 0;
  }
  return build_report_opts(this->remote_id(), rx, c_to_f10(room_c), c_to_f10(set_c), mode, ask,
                           (o->caps & CAP_POWER) ? power_step(o->power) : -1,
                           (o->caps & CAP_WINDOW) ? (o->window ? 1 : 0) : -1, left);
}

std::string TempcoProbe::set_room_opts(size_t room, float max_c, int power, bool window) {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  if (room >= this->rooms_.n || room >= 12)
    return "pièce inconnue";
  if (!(max_c >= 5.5f && max_c <= 30.0f))
    return "température max entre 5,5 et 30 °C";
  RoomOpts &o = this->opts_.r[room];
  int16_t conf = this->temps_.t[room][SLOT_CONFORT];
  set_max_temp(this->temps_, o, room, (int16_t) lroundf(max_c * 10.0f));
  bool radio = o.power != power_step(power) || (o.window != 0) != window;
  o.power = power_step(power);
  o.window = window ? 1 : 0;
  this->opts_pref_.save(&this->opts_);
  bool capped = conf != this->temps_.t[room][SLOT_CONFORT];
  if (capped)
    this->temps_pref_.save(&this->temps_);
  // Tell the radiator now: its last order again (capped if needed), else its own
  // state through the keep-alive.
  if (radio || (capped && this->last_order_[room] == 0x00)) {
    if (this->last_order_[room] == 0x04) {
      this->queue_order_(room, 0x04, this->max_of_(room) / 10.0f);
      return "";
    }
    if (this->last_order_[room] != 0xff)
      return this->room_command(room, this->last_order_[room]);
    this->last_tx_ms_[room] = 0;
  }
  return "";
}

void TempcoProbe::set_room_caps(size_t room, bool window, bool power, float offset_c) {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  if (room >= 12)
    return;
  RoomOpts &o = this->opts_.r[room];
  uint8_t caps = (uint8_t) ((window ? CAP_WINDOW : 0) | (power ? CAP_POWER : 0));
  int off = (int) lroundf(offset_c * 10.0f);
  off = off < -30 ? -30 : off > 30 ? 30 : off;
  if (caps == o.caps && off == o.offset_c10)
    return;
  bool radio = caps != o.caps;
  o.caps = caps;
  o.offset_c10 = (int8_t) off;
  this->opts_pref_.save(&this->opts_);
  // The reports change form: tell the radiator now.
  if (radio && room < this->rooms_.n) {
    if (this->last_order_[room] == 0x04)
      this->queue_order_(room, 0x04, this->max_of_(room) / 10.0f);
    else if (this->last_order_[room] != 0xff)
      this->room_command(room, this->last_order_[room]);
  }
}

float TempcoProbe::shown_c_(size_t i, float raw_c) const {
  return i < 12 ? raw_c + this->opts_.r[i].offset_c10 / 10.0f : raw_c;
}

void TempcoProbe::set_layout(const std::string &order, uint16_t hidden, uint8_t elems) {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  HomeLayout l;
  l.n = 0;
  size_t k = 0;
  while (k < order.size() && l.n < 12) {
    int v = atoi(order.c_str() + k);
    bool dup = false;
    for (size_t m = 0; m < l.n; m++)
      dup |= l.order[m] == v;
    if (v >= 0 && v < 12 && !dup)
      l.order[l.n++] = (uint8_t) v;
    size_t c = order.find(',', k);
    if (c == std::string::npos)
      break;
    k = c + 1;
  }
  l.hidden = hidden & 0x0fff;
  l.elems = elems & 0x07;
  this->layout_ = l;
  this->layout_pref_.save(&this->layout_);
}

void TempcoProbe::set_keepalive_min(uint8_t m) {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  this->keepalive_min_ = m > 60 ? 60 : m;
  this->keepalive_pref_.save(&this->keepalive_min_);
}

void TempcoProbe::keepalive_tick_() {
  const uint32_t PERIOD_MS = (uint32_t) this->keepalive_min_ * 60000UL;
  uint32_t now = millis();
  if (this->keepalive_min_ == 0 || now < 60000 || now - this->keepalive_ms_ < 10000)
    return;
  this->keepalive_ms_ = now;
  if (this->tx_switch_ == nullptr || !this->tx_switch_->state || !this->cmd_q_.empty())
    return;
  const auto &devs = this->registry_.devices();
  for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
    const RoomCfg &r = this->rooms_.rooms[i];
    if (r.rx_id == 0 || (this->last_tx_ms_[i] != 0 && now - this->last_tx_ms_[i] < PERIOD_MS))
      continue;
    auto rx = devs.find(r.rx_id);
    bool known = rx != devs.end();
    // The state the module wants (its last order), else the one the radiator
    // reports; nothing to say before either is known.
    uint8_t mode;
    float set_c;
    if (this->last_order_[i] != 0xff) {
      mode = this->last_order_[i];
      set_c = mode == 0x04 ? this->max_of_(i) / 10.0f : mode_temp(this->temps_, i, mode) / 10.0f;
    } else if (known && rx->second.has_setpoint && mode_slot(rx->second.mode) >= 0) {
      mode = rx->second.mode;
      set_c = rx->second.setpoint_c;
    } else {
      continue;
    }
    float room_c = known && rx->second.has_room ? rx->second.room_c : 20.0f;
    QueuedCmd q;
    q.frame = this->report_(i, r.rx_id, room_c, set_c, mode, false);
    q.times = 2;  // twice, 0.5 s apart, like the remote
    this->cmd_q_.push_back(q);
    this->last_tx_ms_[i] = now;
    ESP_LOGD(TAG, "nouvelles à %s", std::string(r.name, strnlen(r.name, NAME_LEN)).c_str());
    return;  // one room per pass: the others follow 10 s apart
  }
}

void TempcoProbe::queue_poll_(uint32_t rx, uint32_t delay_ms) {
  QueuedCmd q;
  q.frame = build_poll(this->remote_id(), rx);
  q.times = 1;
  q.not_before = millis() + delay_ms;
  this->cmd_q_.push_back(q);
}

void TempcoProbe::cmd_tick_() {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  uint32_t now = millis();
  // After a restart, the state of every radiator is unknown: ask each one
  // (20 s after boot, then one every 1.5 s through the queue).
  if (!this->boot_polled_ && now > 20000) {
    this->boot_polled_ = true;
    if (this->tx_switch_ != nullptr && this->tx_switch_->state) {
      for (size_t i = 0; i < this->rooms_.n; i++)
        if (this->rooms_.rooms[i].rx_id != 0)
          this->queue_poll_(this->rooms_.rooms[i].rx_id, 0);
    }
  }
  if (this->cmd_q_.empty() || this->test_ != TEST_NONE || this->pair_ != PAIR_NONE)
    return;
  QueuedCmd &q = this->cmd_q_.front();
  uint32_t gap = q.sent == 0 ? 1500 : 500;
  if ((this->cmd_last_ms_ != 0 && now - this->cmd_last_ms_ < gap) || (int32_t) (now - q.not_before) < 0)
    return;
  this->send_(q.frame);
  this->cmd_last_ms_ = now;
  if (++q.sent >= q.times)
    this->cmd_q_.erase(this->cmd_q_.begin());
}

void TempcoProbe::test_tick_() {
  if (this->test_ == TEST_NONE)
    return;
  uint32_t now = millis();
  uint8_t max_sends = this->test_ == TEST_POLL ? POLL_SENDS : this->test_ == TEST_COMMAND ? 2 : 1;
  uint32_t gap = this->test_ == TEST_COMMAND ? 500 : 1000;
  if (this->test_sends_ < max_sends && (this->test_sends_ == 0 || now - this->test_last_send_ms_ >= gap)) {
    this->send_(this->test_frame_);
    this->test_sends_++;
    this->test_last_send_ms_ = now;
    return;
  }
  if (now - this->test_start_ms_ >= TEST_MS) {
    if (this->test_ == TEST_POLL) {
      this->finish_test_("Interrogation : aucune réponse de " + id_text(this->test_to_) +
                             ". Le récepteur n'émet peut-être pas (liaison à sens unique), ou les IDs ne "
                             "correspondent pas à une paire télécommande/récepteur.",
                         false);
    } else if (this->test_ == TEST_COMMAND) {
      this->finish_test_("Consigne envoyée à " + id_text(this->test_to_) +
                             " (2 fois). Le récepteur ne répond pas par radio : regardez son voyant "
                             "(couleur du mode) ou la chauffe du radiateur.",
                         true);
    } else {
      this->finish_test_("Rejeu envoyé, aucune réponse radio de " + id_text(this->test_to_) +
                             ". Normal si la liaison est à sens unique : regardez si le radiateur a réagi "
                             "(voyant, consigne).",
                         false);
    }
  }
}

void TempcoProbe::send_(const std::vector<uint8_t> &frame) {
  if (this->tx_switch_ == nullptr || !this->tx_switch_->state)
    return;
  auto err = this->radio_->transmit_packet(frame);
  if (err != cc1101::CC1101Error::NONE)
    ESP_LOGW(TAG, "émission impossible (erreur %d)", (int) err);
  else {
    ESP_LOGI(TAG, "émis %s", hex_bytes(frame).c_str());
    // In the listening window too (signal 0 dBm = sent by the module), so the
    // export shows what the module sent.
    std::vector<uint8_t> with_len = frame;
    with_len.insert(with_len.begin(), (uint8_t) frame.size());
    this->ring_.push(with_len, millis(), 0.0f, 0.0f);
    if (frame.size() >= 9) {
      uint32_t to = get_u32(with_len, 6);
      for (size_t i = 0; i < this->rooms_.n && i < 12; i++)
        if (this->rooms_.rooms[i].rx_id == to)
          this->asked_ms_[i] = millis();
    }
  }
}

void TempcoProbe::finish_test_(const std::string &msg, bool ok) {
  this->test_ = TEST_NONE;
  if (ok)
    ESP_LOGI(TAG, "%s", msg.c_str());
  else
    ESP_LOGW(TAG, "%s", msg.c_str());
  this->set_result_(msg);
}

void TempcoProbe::set_result_(const std::string &msg) {
  {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    this->result_ = msg;
  }
  if (this->result_sensor_ != nullptr)
    this->result_sensor_->publish_state(msg.size() > 250 ? msg.substr(0, 247) + "..." : msg);
}

void TempcoProbe::take_latest_link() {
  uint32_t from, to;
  if (!this->registry_.latest_link(from, to)) {
    this->set_result_("aucun échange entre deux appareils entendu pour l'instant");
    return;
  }
  this->set_ids(id_text(from), id_text(to));
  this->set_result_("IDs repris du dernier échange : " + id_text(from) + " -> " + id_text(to));
}

void TempcoProbe::log_summary() {
  uint32_t now = millis();
  auto lines = this->registry_.details(now);
  ESP_LOGI(TAG,
           "=== récapitulatif : %u trames valides, %u d'un autre format ===", (unsigned) this->registry_.valid_frames(),
           (unsigned) this->registry_.other_frames());
  if (lines.empty())
    ESP_LOGI(TAG, "rien entendu pour l'instant (réglage : %s)", presets()[this->preset_].name);
  for (auto &l : lines)
    ESP_LOGI(TAG, "%s", l.c_str());
}

void TempcoProbe::publish_counts_() {
  if (this->valid_sensor_ != nullptr)
    this->valid_sensor_->publish_state(this->registry_.valid_frames());
  if (this->other_sensor_ != nullptr)
    this->other_sensor_->publish_state(this->registry_.other_frames());
}

// ---------------------------------------------------------------------------
// Web app: settings saved on the module

void TempcoProbe::on_id_text(ProbeIdText *t, const std::string &value) {
  if (t == this->emitter_text_)
    this->set_ids(value, this->target_);
  else
    this->set_ids(this->emitter_, value);
}

void TempcoProbe::set_ids(const std::string &emitter, const std::string &target) {
  std::string e = clean_id(emitter), r = clean_id(target);
  {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    this->emitter_ = e;
    this->target_ = r;
  }
  if (this->emitter_text_ != nullptr)
    this->emitter_text_->publish_state(e);
  if (this->target_text_ != nullptr)
    this->target_text_->publish_state(r);
}

void TempcoProbe::select_preset(size_t index) {
  if (index >= presets().size())
    return;
  this->apply_preset(index);
  if (this->preset_select_ != nullptr)
    this->preset_select_->publish_state(index);
}

void TempcoProbe::set_crc(bool on) {
  if (this->crc_switch_ != nullptr)
    this->crc_switch_->publish_state(on);
  this->set_crc_filter(on);
}

void TempcoProbe::set_tx(bool on) {
  if (this->tx_switch_ != nullptr)
    this->tx_switch_->publish_state(on);
  this->on_tx_switch(on);
}

std::string TempcoProbe::device_name_(uint32_t id) const {
  std::string n = get_name(this->names_, id);
  if (!n.empty())
    return n;
  for (size_t i = 0; i < this->rooms_.n; i++) {
    const RoomCfg &r = this->rooms_.rooms[i];
    std::string rn(r.name, strnlen(r.name, NAME_LEN));
    if (r.rx_id == id)
      return "Radiateur " + rn;
    if (r.tx_id == id)
      return "Télécommande " + rn;
  }
  return "";
}

bool TempcoProbe::set_device_name(uint32_t id, const std::string &name) {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  if (!set_name(this->names_, id, name))
    return false;
  this->save_names_();
  return true;
}

bool TempcoProbe::save_room(int index, const std::string &name, uint16_t watts, uint32_t rx, uint32_t tx) {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  if (!set_room(this->rooms_, index, name, watts, rx, tx))
    return false;
  this->save_rooms_();
  this->mqtt_was_connected_ = false;
  return true;
}

bool TempcoProbe::delete_room(size_t index) {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  if (!remove_room(this->rooms_, index))
    return false;
  this->history_.drop_room((uint8_t) index);
  this->hist_dirty_ = true;
  // The per-room settings follow their room.
  for (size_t i = index; i + 1 < 12; i++) {
    memcpy(this->temps_.t[i], this->temps_.t[i + 1], sizeof(this->temps_.t[i]));
    this->opts_.r[i] = this->opts_.r[i + 1];
    this->last_order_[i] = this->last_order_[i + 1];
    this->last_tx_ms_[i] = this->last_tx_ms_[i + 1];
    this->asked_ms_[i] = this->asked_ms_[i + 1];
    this->link_[i] = this->link_[i + 1];
    this->boost_until_ms_[i] = this->boost_until_ms_[i + 1];
    this->boost_prev_[i] = this->boost_prev_[i + 1];
  }
  if (index < 12) {
    RoomTemps def;
    temps_default(def);
    memcpy(this->temps_.t[11], def.t[11], sizeof(def.t[11]));
    this->opts_.r[11] = RoomOpts{};
    this->last_order_[11] = 0xff;
    this->last_tx_ms_[11] = 0;
    this->asked_ms_[11] = 0;
    this->link_[11] = LinkWatch{};
    this->boost_until_ms_[11] = 0;
  }
  this->temps_pref_.save(&this->temps_);
  this->opts_pref_.save(&this->opts_);
  // The home layout follows too.
  HomeLayout l = this->layout_;
  this->layout_.n = 0;
  for (size_t k = 0; k < l.n; k++) {
    if (l.order[k] == index)
      continue;
    this->layout_.order[this->layout_.n++] = l.order[k] > index ? l.order[k] - 1 : l.order[k];
  }
  uint16_t low = l.hidden & ((1u << index) - 1), high = (l.hidden >> (index + 1)) << index;
  this->layout_.hidden = (low | high) & 0x0fff;
  this->layout_pref_.save(&this->layout_);
  this->save_rooms_();
  this->mqtt_was_connected_ = false;  // publish the discovery again
  return true;
}

void TempcoProbe::set_title(const std::string &title) {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  copy_name(this->settings_.title, title.empty() ? std::string("Chauffage maison") : title);
  this->save_settings_();
}

void TempcoProbe::set_sample_interval(uint16_t minutes) {
  if (minutes < 1 || minutes > 30)
    return;
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  this->settings_.interval_min = minutes;
  this->save_settings_();
}

void TempcoProbe::save_rooms_() { this->rooms_pref_.save(&this->rooms_); }
void TempcoProbe::save_names_() { this->names_pref_.save(&this->names_); }
void TempcoProbe::save_settings_() { this->settings_pref_.save(&this->settings_); }

// One sample per room every interval: what its radiator (or its remote) said last.
void TempcoProbe::sample_tick_() {
  uint32_t now = millis();
  uint32_t every = (uint32_t) this->settings_.interval_min * 60000;
  if (this->last_sample_ms_ != 0 && now - this->last_sample_ms_ < every)
    return;
  if (this->last_sample_ms_ == 0 && now < 60000)
    return;  // the first one a minute after boot
  uint32_t emin = this->epoch_min_();
  if (emin == 0)
    return;  // no clock yet (NTP): the samples are dated
  this->last_sample_ms_ = now;
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  const auto &devs = this->registry_.devices();
  // Older than this, a value is not "now" any more.
  uint32_t fresh = every * 2 + 300000;
  for (size_t i = 0; i < this->rooms_.n; i++) {
    const RoomCfg &r = this->rooms_.rooms[i];
    Sample s;
    s.minute = emin;
    s.room = (uint8_t) i;
    auto rx = devs.find(r.rx_id);
    if (rx != devs.end() && now - rx->second.last_ms < fresh) {
      const Registry::Dev &d = rx->second;
      if (d.has_room)
        s.temp = (int16_t) lroundf(this->shown_c_(i, d.room_c) * 10);
      if (d.has_setpoint) {
        s.set = (int16_t) lroundf(d.setpoint_c * 10);
        s.mode = d.mode;
      }
      if (d.has_power)
        s.power = d.power;
    }
    auto tx = devs.find(r.tx_id);
    if (s.set == NO_TEMP && tx != devs.end() && tx->second.has_setpoint && now - tx->second.state_ms < fresh * 6) {
      s.set = (int16_t) lroundf(tx->second.setpoint_c * 10);
      s.mode = tx->second.mode;
    }
    if (s.temp != NO_TEMP || s.set != NO_TEMP || s.power != 0xff) {
      this->history_.add(s);
      this->hist_dirty_ = true;
    }
  }
}

// ---------------------------------------------------------------------------
// Web app: JSON (called from the web server's task, under the mutex)

static std::string num_or_null(bool has, float v) { return has ? json_num1(v) : std::string("null"); }

std::string TempcoProbe::json_state() {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  uint32_t now = millis();
  std::string j = "{\"now\":" + std::to_string(now);
  j += ",\"version\":" + json_str(this->version_);
  j += ",\"title\":" + json_str(std::string(this->settings_.title, strnlen(this->settings_.title, 32)));
  j += ",\"interval\":" + std::to_string(this->settings_.interval_min);
  j += ",\"preset\":" + std::to_string(this->preset_) + ",\"presets\":[";
  for (size_t i = 0; i < presets().size(); i++)
    j += (i ? "," : "") + json_str(presets()[i].name);
  j += "],\"crc\":" + std::string(this->crc_switch_ == nullptr || this->crc_switch_->state ? "true" : "false");
  j += ",\"tx\":" + std::string(this->tx_switch_ != nullptr && this->tx_switch_->state ? "true" : "false");
  j += ",\"emitter\":" + json_str(this->emitter_) + ",\"target\":" + json_str(this->target_);
  j += ",\"result\":" + json_str(this->result_);
  j += ",\"testing\":" + std::string(this->test_ != TEST_NONE ? "true" : "false");
  j += ",\"ctrl\":" + json_str(id_text(this->ctrl_id_));
  j += ",\"module_id\":" + json_str(id_text(this->remote_id()));
  j += ",\"pending\":" + std::to_string(this->cmd_q_.size());
  j += ",\"keepalive\":" + std::to_string(this->keepalive_min_);
  j += ",\"layout\":{\"order\":[";
  for (size_t k = 0; k < this->layout_.n; k++)
    j += (k ? "," : "") + std::to_string(this->layout_.order[k]);
  j += "],\"hidden\":" + std::to_string(this->layout_.hidden) + ",\"elems\":" + std::to_string(this->layout_.elems) +
       "}";
  j += ",\"time_ok\":" + std::string(this->epoch_min_() ? "true" : "false");
  j += ",\"auth\":" + std::string(this->auth_set() ? "true" : "false");
  j += ",\"cold\":" + json_num1(this->settings_.cold_c10 / 10.0f);
  bool mq_conn = false;
#ifdef USE_MQTT
  mq_conn = mqtt::global_mqtt_client != nullptr && mqtt::global_mqtt_client->is_connected();
#endif
  j += ",\"mqtt\":{\"enabled\":" + std::string(this->mqtt_.enabled ? "true" : "false") +
       ",\"host\":" + json_str(this->mqtt_.host) + ",\"port\":" + std::to_string(this->mqtt_.port) +
       ",\"user\":" + json_str(this->mqtt_.user) + ",\"has_pass\":" + (this->mqtt_.pass[0] ? "true" : "false") +
       ",\"connected\":" + (mq_conn ? "true" : "false") + "}";
  j += ",\"pairing\":" + std::to_string((int) this->pair_);
  j += ",\"pair_left\":" +
       std::to_string(this->pair_ == PAIR_BEACON ? (int32_t) (this->pair_until_ms_ - now) / 1000 : 0);
  j += ",\"paired\":" + json_str(this->paired_rx_ ? id_text(this->paired_rx_) : std::string(""));
  j += ",\"corr\":" + json_num1(this->settings_.corr_ready ? this->settings_.corr_hz / 1000 : NAN);
  j += ",\"valid\":" + std::to_string(this->registry_.valid_frames());
  j += ",\"other\":" + std::to_string(this->registry_.other_frames());
  j +=
      ",\"buffered\":" + std::to_string(this->ring_.size()) + ",\"capacity\":" + std::to_string(this->ring_.capacity());
  j += ",\"last\":" + std::to_string(this->ring_.last_seq());
  j += ",\"hist_used\":" + std::to_string(this->history_.size()) +
       ",\"hist_capacity\":" + std::to_string(this->history_.capacity());

  const auto &devs = this->registry_.devices();
  j += ",\"devices\":[";
  bool first = true;
  for (const auto &kv : devs) {
    const Registry::Dev &d = kv.second;
    j += first ? "{" : ",{";
    first = false;
    j += "\"id\":" + json_str(id_text(kv.first)) + ",\"to\":" + json_str(id_text(d.last_to));
    j += ",\"name\":" + json_str(this->device_name_(kv.first));
    j += ",\"count\":" + std::to_string(d.count) + ",\"rssi\":" + json_num1(d.rssi);
    j += ",\"foff\":" + json_num1(d.foff_n > 0 ? d.foff_sum / (float) d.foff_n : 0.0f);
    j += ",\"cmds\":[";
    for (uint8_t i = 0; i < d.n_cmds; i++) {
      char b[4];
      snprintf(b, sizeof(b), "%02x", d.cmds[i]);
      j += (i ? ",\"" : "\"") + std::string(b) + "\"";
    }
    j += "],\"room\":" + num_or_null(d.has_room, d.room_c);
    j += ",\"set\":" + num_or_null(d.has_setpoint, d.setpoint_c);
    j += ",\"mode\":" + (d.has_setpoint ? std::to_string(d.mode) : std::string("null"));
    j += ",\"power\":" + (d.has_power ? std::to_string(d.power) : std::string("null"));
    j += ",\"ms\":" + std::to_string(d.last_ms) + "}";
  }
  j += "],\"rooms\":[";
  for (size_t i = 0; i < this->rooms_.n; i++) {
    const RoomCfg &r = this->rooms_.rooms[i];
    j += i ? ",{" : "{";
    j += "\"name\":" + json_str(std::string(r.name, strnlen(r.name, NAME_LEN)));
    j += ",\"watts\":" + std::to_string(r.watts);
    j += ",\"rx\":" + json_str(r.rx_id ? id_text(r.rx_id) : std::string(""));
    j += ",\"tx\":" + json_str(r.tx_id ? id_text(r.tx_id) : std::string(""));
    auto rx = devs.find(r.rx_id);
    auto tx = devs.find(r.tx_id);
    bool has_rx = rx != devs.end();
    const Registry::Dev *set_src = nullptr;
    if (has_rx && rx->second.has_setpoint)
      set_src = &rx->second;
    else if (tx != devs.end() && tx->second.has_setpoint)
      set_src = &tx->second;
    j += ",\"temp\":" + num_or_null(has_rx && rx->second.has_room, has_rx ? this->shown_c_(i, rx->second.room_c) : 0);
    j += ",\"set\":" + num_or_null(set_src != nullptr, set_src ? set_src->setpoint_c : 0);
    j += ",\"mode\":" + (set_src ? std::to_string(set_src->mode) : std::string("null"));
    j += ",\"power\":" + (has_rx && rx->second.has_power ? std::to_string(rx->second.power) : std::string("null"));
    j += ",\"on\":" +
         (has_rx && rx->second.has_heating ? std::string(rx->second.heating ? "true" : "false") : std::string("null"));
    if (i < 12) {
      j += ",\"tc\":" + json_num1(this->temps_.t[i][SLOT_CONFORT] / 10.0f) +
           ",\"te\":" + json_num1(this->temps_.t[i][SLOT_ECO] / 10.0f) +
           ",\"th\":" + json_num1(this->temps_.t[i][SLOT_HORS_GEL] / 10.0f) +
           ",\"ordre\":" + (this->last_order_[i] == 0xff ? std::string("null") : std::to_string(this->last_order_[i])) +
           ",\"cw\":" + ((this->opts_.r[i].caps & CAP_WINDOW) ? "true" : "false") +
           ",\"cp\":" + ((this->opts_.r[i].caps & CAP_POWER) ? "true" : "false") +
           ",\"off\":" + json_num1(this->opts_.r[i].offset_c10 / 10.0f) + ",\"boost\":" +
           (this->last_order_[i] == 0x04 && (int32_t) (this->boost_until_ms_[i] - now) > 0
                ? std::to_string((this->boost_until_ms_[i] - now) / 1000)
                : std::string("null")) +
           ",\"max\":" + json_num1(this->opts_.r[i].max_c10 / 10.0f) +
           ",\"pw\":" + std::to_string(power_step(this->opts_.r[i].power)) +
           ",\"win\":" + (this->opts_.r[i].window ? "true" : "false");
    }
    j += ",\"ms\":" + (has_rx ? std::to_string(rx->second.last_ms) : std::string("null"));
    j += ",\"rssi\":" + (has_rx ? json_num1(rx->second.rssi) : std::string("null"));
    RoomAlert al = this->alert_of_(i, now);
    j += std::string(",\"silent\":") + (al.silent ? "true" : "false") + ",\"cold\":" + (al.cold ? "true" : "false") +
         ",\"lost\":" + (al.lost ? "true" : "false") + "}";
  }
  j += "],\"names\":{";
  for (size_t i = 0; i < this->names_.n; i++)
    j += (i ? "," : "") + json_str(id_text(this->names_.e[i].id)) + ":" +
         json_str(std::string(this->names_.e[i].name, strnlen(this->names_.e[i].name, NAME_LEN)));
  j += "}}";
  return j;
}

std::string TempcoProbe::json_frames(uint32_t after) {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  bool lost = false;
  // At most 60 frames per answer: the page asks again at once while there are more.
  auto list = this->ring_.since(after, 60, lost);
  std::string j = "{\"now\":" + std::to_string(millis()) + ",\"last\":" + std::to_string(this->ring_.last_seq()) +
                  ",\"lost\":" + (lost ? "true" : "false") + ",\"frames\":[";
  bool first = true;
  for (const StoredFrame *f : list) {
    std::vector<uint8_t> p(f->data, f->data + f->len);
    j += first ? "{" : ",{";
    first = false;
    j += "\"n\":" + std::to_string(f->seq) + ",\"ms\":" + std::to_string(f->ms) + ",\"r\":" + std::to_string(f->rssi);
    j += ",\"f\":" + json_num1(f->foff_10hz / 100.0f) + ",\"h\":" + json_str(hex_bytes(p));
    j += ",\"d\":" + json_str(describe(p)) + ",\"e\":" + ((is_e3_layout(p) && app_crc_ok(p)) ? "1" : "0") + "}";
  }
  return j + "]}";
}

std::string TempcoProbe::json_history(int room, uint32_t hours) {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  uint32_t now_min = this->epoch_min_();
  uint32_t from = now_min > hours * 60 ? now_min - hours * 60 : 0;
  std::string j = "{\"time_ok\":" + std::string(now_min ? "true" : "false") +
                  ",\"now_min\":" + std::to_string(now_min) +
                  ",\"interval\":" + std::to_string(this->settings_.interval_min) + ",\"rooms\":[";
  bool first = true;
  for (size_t i = 0; i < this->rooms_.n; i++) {
    if (room >= 0 && (size_t) room != i)
      continue;
    auto samples = this->history_.query((int) i, from);
    Stats st = room_stats(samples, this->settings_.interval_min, this->rooms_.rooms[i].watts);
    j += first ? "{" : ",{";
    first = false;
    j += "\"i\":" + std::to_string(i) + ",\"stats\":{\"min\":" + num_or_null(st.has_temp, st.min_c) +
         ",\"max\":" + num_or_null(st.has_temp, st.max_c) + ",\"hours\":" + json_num1(st.heat_hours) +
         ",\"share\":" + std::to_string((int) lroundf(st.heat_share * 100)) + ",\"kwh\":" + json_num1(st.kwh) + "}";
    // At most ~300 points per room: one sample in `stride`.
    size_t stride = samples.size() / 300 + 1;
    j += ",\"s\":[";
    for (size_t k = 0; k < samples.size(); k += stride) {
      const Sample &s = samples[k];
      j += k ? ",[" : "[";
      j += std::to_string(s.minute) + "," + (s.temp == NO_TEMP ? "null" : json_num1(s.temp / 10.0f)) + "," +
           (s.set == NO_TEMP ? "null" : json_num1(s.set / 10.0f)) + "," +
           (s.power == 0xff ? "null" : std::to_string(s.power)) + "," +
           (s.mode == 0xff ? "null" : std::to_string(s.mode)) + "]";
    }
    j += "]}";
  }
  return j + "]}";
}

// ---------------------------------------------------------------------------
// Pairing, like the remotes

void TempcoProbe::start_pairing() {
  if (this->tx_switch_ == nullptr || !this->tx_switch_->state) {
    this->set_result_("Appairage non lancé : activez d'abord « Autoriser l'émission »");
    return;
  }
  if (this->test_ != TEST_NONE || this->pair_ != PAIR_NONE) {
    this->set_result_("Appairage non lancé : un test ou un appairage est déjà en cours");
    return;
  }
  this->pair_ = PAIR_BEACON;
  this->pair_until_ms_ = millis() + PAIRING_MS;
  this->pair_last_beacon_ms_ = 0;
  this->pair_rx_ = 0;
  this->set_result_("Appairage en cours (2 min) en tant que " + id_text(this->ctrl_id_) +
                    " : mettez le radiateur en mode appairage (bouton du récepteur 5 s, voyant orange "
                    "clignotant).");
  ESP_LOGI(TAG, "appairage : balises en tant que %s pendant 2 min", id_text(this->ctrl_id_).c_str());
}

void TempcoProbe::cancel_pairing(const char *why) {
  if (this->pair_ == PAIR_NONE)
    return;
  this->pair_ = PAIR_NONE;
  this->cancel_timeout("accept");
  this->set_result_(std::string("Appairage arrêté : ") + why);
  ESP_LOGW(TAG, "appairage arrêté : %s", why);
}

void TempcoProbe::finish_pairing_(bool confirmed) {
  this->pair_ = PAIR_NONE;
  this->paired_rx_ = this->pair_rx_;
  this->set_ids(id_text(this->pair_as_), id_text(this->pair_rx_));
  std::string who = id_text(this->pair_rx_);
  std::string name = get_name(this->names_, this->pair_rx_);
  if (!name.empty())
    who = name + " (" + who + ")";
  if (confirmed)
    this->set_result_("Appairage réussi : " + who + " a confirmé. Le module est maintenant sa télécommande (" +
                      id_text(this->pair_as_) + ") : « Envoyer la consigne » le pilote, et il répond par son état.");
  else
    this->set_result_("Appairage probable de " + who + " : acceptation envoyée, pas de confirmation entendue. " +
                      "Essayez « Envoyer la consigne » et regardez le voyant du récepteur.");
  ESP_LOGI(TAG, "appairage %s de %s en tant que %s", confirmed ? "confirmé" : "probable", who.c_str(),
           id_text(this->pair_as_).c_str());
}

void TempcoProbe::after_pairing_(uint32_t rx) {
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  for (size_t i = 0; i < this->rooms_.n && i < 12; i++) {
    if (this->rooms_.rooms[i].rx_id != rx)
      continue;
    // The room's last order, else confort: the receiver has no mode yet (08).
    uint8_t m = this->last_order_[i];
    this->room_command(i, m == 0x04 ? this->boost_prev_[i] : m != 0xff ? m : 0x00);
    return;
  }
  this->queue_poll_(rx, 0);  // not in a room yet: just its state
}

void TempcoProbe::pairing_tick_() {
  if (this->pair_ == PAIR_NONE)
    return;
  uint32_t now = millis();
  if (this->pair_ == PAIR_BEACON) {
    if ((int32_t) (now - this->pair_until_ms_) > 0) {
      this->cancel_pairing("aucun radiateur n'a demandé à rejoindre en 2 min. Vérifiez qu'il clignote orange, "
                           "rapprochez le module, ou essayez un autre réglage radio.");
      return;
    }
    if (this->pair_last_beacon_ms_ == 0 || now - this->pair_last_beacon_ms_ >= 1000) {
      this->pair_last_beacon_ms_ = now;
      // The call of the Deco/Delta remotes.
      this->send_(build_call(0xd0000000 | (this->ctrl_id_ & 0x00ffffff)));
    }
    return;
  }
  // Joined: the receiver's 01 ends the pairing; if it stays silent, the accept
  // was probably heard.
  if (now - this->pair_join_ms_ > 15000)
    this->finish_pairing_(false);
}

// Average offset of the frames heard (signal - tuned): after 8 frames the first
// time (1 while pairing), then every 32 if more than 3 kHz off.
void TempcoProbe::calibrate_(float foff_hz, bool quick) {
  this->cal_sum_ += foff_hz;
  this->cal_n_++;
  if (this->cal_n_ < (this->settings_.corr_ready ? 32 : quick ? 1 : 8))
    return;
  float avg = this->cal_sum_ / this->cal_n_;
  int n = this->cal_n_;
  this->cal_sum_ = 0;
  this->cal_n_ = 0;
  if (this->settings_.corr_ready && fabsf(avg) <= 3000)
    return;
  float c = this->settings_.corr_hz + avg;
  this->settings_.corr_hz = c < -200e3f ? -200e3f : c > 200e3f ? 200e3f : c;
  this->settings_.corr_ready = true;
  this->save_settings_();
  ESP_LOGI(TAG, "correction de fréquence : %.1f kHz (écart moyen %.1f kHz sur %d trames)",
           this->settings_.corr_hz / 1000, avg / 1000, n);
  this->retune_();
}

void TempcoProbe::retune_() {
  const Preset &p = presets()[this->preset_];
  this->radio_->set_idle();
  this->radio_->set_frequency(p.freq_hz + this->settings_.corr_hz);
  this->radio_->begin_rx();
}

// ---------------------------------------------------------------------------
// Clock, history in flash, alerts, security, Home Assistant (MQTT)

uint32_t TempcoProbe::epoch_min_() {
  if (this->time_ == nullptr)
    return 0;
  ESPTime t = this->time_->utcnow();
  return t.is_valid() ? (uint32_t) (t.timestamp / 60) : 0;
}

void TempcoProbe::on_shutdown() {
  if (this->hist_dirty_)
    this->save_history_now();
}

void TempcoProbe::load_history_() {
#ifdef USE_ESP32
  nvs_handle_t h;
  if (nvs_open("tempco", NVS_READONLY, &h) != ESP_OK)
    return;
  size_t len = 0;
  if (nvs_get_blob(h, "hist", nullptr, &len) == ESP_OK && len > 0) {
    std::vector<uint8_t> buf(len);
    if (nvs_get_blob(h, "hist", buf.data(), &len) == ESP_OK && this->history_.load(buf.data(), len))
      ESP_LOGI(TAG, "historique rechargé : %u relevés", (unsigned) this->history_.size());
  }
  nvs_close(h);
#endif
}

void TempcoProbe::save_history_now() {
  this->last_hist_save_ms_ = millis();
#ifdef USE_ESP32
  std::vector<uint8_t> blob;
  {
    std::lock_guard<std::recursive_mutex> lock(this->mu_);
    blob = this->history_.serialize();
    this->hist_dirty_ = false;
  }
  nvs_handle_t h;
  esp_err_t err = nvs_open("tempco", NVS_READWRITE, &h);
  if (err == ESP_OK) {
    err = nvs_set_blob(h, "hist", blob.data(), blob.size());
    if (err == ESP_OK)
      err = nvs_commit(h);
    nvs_close(h);
  }
  if (err != ESP_OK)
    ESP_LOGW(TAG, "historique non sauvegardé (erreur %d)", (int) err);
  else
    ESP_LOGD(TAG, "historique sauvegardé : %u octets", (unsigned) blob.size());
#endif
}

RoomAlert TempcoProbe::alert_of_(size_t i, uint32_t now) {
  const RoomCfg &r = this->rooms_.rooms[i];
  const auto &devs = this->registry_.devices();
  auto rx = devs.find(r.rx_id);
  bool heard = r.rx_id != 0 && rx != devs.end();
  RoomAlert a =
      room_alert(r.rx_id != 0, heard, heard ? now - rx->second.last_ms : 0, heard && rx->second.has_room,
                 heard ? this->shown_c_(i, rx->second.room_c) : 0, this->settings_.cold_c10 / 10.0f, now, SILENT_MS);
  a.lost = i < 12 && heard && !a.silent && this->link_[i].lost();
  return a;
}

void TempcoProbe::set_cold_threshold(float c) {
  if (!(c >= 0 && c <= 20))
    return;
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  this->settings_.cold_c10 = (int16_t) lroundf(c * 10);
  this->save_settings_();
}

bool TempcoProbe::set_web_password(const std::string &pass) {
  if (pass.size() < 8 || pass.size() >= sizeof(this->auth_.pass))
    return false;
  memset(this->auth_.pass, 0, sizeof(this->auth_.pass));
  memcpy(this->auth_.pass, pass.data(), pass.size());
  this->auth_pref_.save(&this->auth_);
  global_preferences->sync();
  ESP_LOGI(TAG, "mot de passe de l'application changé");
  return true;
}

bool TempcoProbe::save_mqtt(bool enabled, const std::string &host, uint16_t port, const std::string &user,
                            const std::string &pass, bool keep_pass) {
  if (host.size() >= sizeof(this->mqtt_.host) || user.size() >= sizeof(this->mqtt_.user) ||
      pass.size() >= sizeof(this->mqtt_.pass) || port == 0)
    return false;
  MqttCfg c = this->mqtt_;
  c.enabled = enabled && !host.empty();
  memset(c.host, 0, sizeof(c.host));
  memcpy(c.host, host.data(), host.size());
  c.port = port;
  memset(c.user, 0, sizeof(c.user));
  memcpy(c.user, user.data(), user.size());
  if (!keep_pass) {
    memset(c.pass, 0, sizeof(c.pass));
    memcpy(c.pass, pass.data(), pass.size());
  }
  this->mqtt_ = c;
  this->mqtt_pref_.save(&this->mqtt_);
  global_preferences->sync();
  return true;
}

// Home Assistant discovery, one device "the module" with, per room, its
// temperature, setpoint, heating and two alerts. States in <prefix>/piece/<i>.
void TempcoProbe::mqtt_tick_() {
#ifdef USE_MQTT
  auto *m = mqtt::global_mqtt_client;
  if (m == nullptr)
    return;
  bool conn = m->is_connected();
  uint32_t now = millis();
  if (!conn) {
    this->mqtt_was_connected_ = false;
    return;
  }
  const std::string &prefix = m->get_topic_prefix();
  std::string node = App.get_name().c_str();
  bool send_states = now - this->last_mqtt_state_ms_ >= MQTT_STATE_MS;
  if (!this->mqtt_was_connected_) {
    this->mqtt_was_connected_ = true;
    send_states = true;
    const std::string &disc = m->get_discovery_info().prefix;
    if (!disc.empty()) {
      std::lock_guard<std::recursive_mutex> lock(this->mu_);
      std::string dev =
          "{\"ids\":[" + json_str(node) +
          "],\"name\":" + json_str(std::string(this->settings_.title, strnlen(this->settings_.title, 32))) +
          ",\"mf\":\"fquillerier\",\"mdl\":\"Écoute radiateurs (ESP32 + CC1101)\",\"sw\":" + json_str(this->version_) +
          "}";
      struct Ent {
        const char *comp, *key, *label, *extra;
      };
      static const Ent ENTS[] = {
          {"sensor", "temp", "température",
           ",\"unit_of_meas\":\"°C\",\"dev_cla\":\"temperature\",\"stat_cla\":\"measurement\""},
          {"sensor", "set", "consigne", ",\"unit_of_meas\":\"°C\",\"dev_cla\":\"temperature\""},
          {"sensor", "power", "chauffe",
           ",\"unit_of_meas\":\"%\",\"stat_cla\":\"measurement\",\"ic\":\"mdi:radiator\""},
          {"binary_sensor", "silent", "radiateur muet", ",\"dev_cla\":\"problem\",\"pl_on\":\"ON\",\"pl_off\":\"OFF\""},
          {"binary_sensor", "cold", "température basse", ",\"dev_cla\":\"cold\",\"pl_on\":\"ON\",\"pl_off\":\"OFF\""},
          {"binary_sensor", "lost", "liaison perdue", ",\"dev_cla\":\"problem\",\"pl_on\":\"ON\",\"pl_off\":\"OFF\""},
      };
      for (size_t i = 0; i < MAX_ROOMS; i++) {
        for (const Ent &e : ENTS) {
          std::string uid = node + "_p" + std::to_string(i) + "_" + e.key;
          std::string topic = disc + "/" + e.comp + "/" + node + "/p" + std::to_string(i) + "_" + e.key + "/config";
          if (i >= this->rooms_.n) {
            m->publish(topic, std::string(""), 0, true);  // removes a room that no longer exists
            continue;
          }
          std::string room(this->rooms_.rooms[i].name, strnlen(this->rooms_.rooms[i].name, NAME_LEN));
          std::string cfg =
              "{\"name\":" + json_str(room + " " + e.label) + ",\"uniq_id\":" + json_str(uid) +
              ",\"stat_t\":" + json_str(prefix + "/piece/" + std::to_string(i)) + ",\"val_tpl\":\"{{ value_json." +
              e.key + " }}\",\"avty_t\":" + json_str(prefix + "/status") + e.extra +
              // The temperature also carries the rest as attributes (mode, power
              // in W, seconds since the last news), for the Home Assistant card.
              (strcmp(e.key, "temp") == 0 ? ",\"json_attr_t\":" + json_str(prefix + "/piece/" + std::to_string(i))
                                          : std::string("")) +
              ",\"dev\":" + dev + "}";
          m->publish(topic, cfg, 0, true);
        }
      }
      ESP_LOGI(TAG, "Home Assistant : découverte publiée pour %u pièces", (unsigned) this->rooms_.n);
    }
  }
  if (!send_states)
    return;
  this->last_mqtt_state_ms_ = now;
  std::lock_guard<std::recursive_mutex> lock(this->mu_);
  const auto &devs = this->registry_.devices();
  for (size_t i = 0; i < this->rooms_.n; i++) {
    const RoomCfg &r = this->rooms_.rooms[i];
    auto rx = devs.find(r.rx_id);
    bool fresh = rx != devs.end() && now - rx->second.last_ms < SILENT_MS;
    const Registry::Dev *d = fresh ? &rx->second : nullptr;
    RoomAlert al = this->alert_of_(i, now);
    std::string st = "{\"temp\":" + num_or_null(d && d->has_room, d ? this->shown_c_(i, d->room_c) : 0) +
                     ",\"set\":" + num_or_null(d && d->has_setpoint, d ? d->setpoint_c : 0) +
                     ",\"power\":" + (d && d->has_power ? std::to_string(d->power) : std::string("null")) +
                     ",\"silent\":\"" + (al.silent ? "ON" : "OFF") + "\",\"cold\":\"" + (al.cold ? "ON" : "OFF") +
                     "\",\"lost\":\"" + (al.lost ? "ON" : "OFF") +
                     "\",\"mode\":" + (d && d->has_setpoint ? std::to_string(d->mode) : std::string("null")) +
                     ",\"watts\":" + std::to_string(r.watts) + ",\"heard_s\":" +
                     (rx != devs.end() ? std::to_string((now - rx->second.last_ms) / 1000) : std::string("null")) + "}";
    m->publish(prefix + "/piece/" + std::to_string(i), st, 0, true);
  }
#endif
}

}  // namespace tempco_probe
}  // namespace esphome
