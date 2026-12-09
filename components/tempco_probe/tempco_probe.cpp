#include "tempco_probe.h"

#include <cctype>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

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

void ProbeIdText::control(const std::string &value) {
  std::string v;
  for (char ch : value)
    if (ch != ' ')
      v += (char) toupper((unsigned char) ch);
  this->publish_state(v);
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
  // The first one is the E3's (docs/PROTOCOL.md) and the one in the YAML.
  static const std::vector<Preset> P = {
      {"E3 : 868,35 MHz, 38,4 kBd", 868.35e6f, 38383.0f, 19.04e3f},
      {"868,30 MHz, 38,4 kBd", 868.30e6f, 38383.0f, 19.04e3f},
      {"868,35 MHz, 19,2 kBd", 868.35e6f, 19200.0f, 19.04e3f},
      {"868,30 MHz, 9,6 kBd", 868.30e6f, 9600.0f, 19.04e3f},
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
  this->radio_->set_frequency(p.freq_hz);
  this->radio_->begin_rx();
  ESP_LOGI(TAG, "réglage radio : %s", p.name);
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
  this->radio_->register_listener(this);
  if (this->preset_select_ != nullptr)
    this->preset_select_->publish_state((size_t) 0);
  if (this->crc_switch_ != nullptr)
    this->crc_switch_->publish_state(true);
  // Never transmits after a restart until switched on again.
  if (this->tx_switch_ != nullptr)
    this->tx_switch_->publish_state(false);
  if (this->emitter_text_ != nullptr)
    this->emitter_text_->publish_state("");
  if (this->target_text_ != nullptr)
    this->target_text_->publish_state("");
  if (this->devices_sensor_ != nullptr)
    this->devices_sensor_->publish_state(this->registry_.summary(millis()));
  this->set_result_("en écoute, aucun test lancé");
  this->publish_counts_();
  this->set_interval("tick", 250, [this]() {
    this->test_tick_();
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
  this->registry_.add(p, rssi, freq_offset / 1000.0f, now);
  this->counts_dirty_ = true;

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
  if (!is_broadcast(to) && this->emitter_text_ != nullptr && this->target_text_ != nullptr &&
      this->emitter_text_->state.empty() && this->target_text_->state.empty()) {
    this->emitter_text_->publish_state(id_text(from));
    this->target_text_->publish_state(id_text(to));
    ESP_LOGI(TAG, "IDs proposés pour les tests : émetteur %s, récepteur %s", id_text(from).c_str(),
             id_text(to).c_str());
  }
  if (this->test_ != TEST_NONE && from == this->test_to_) {
    char buf[32];
    snprintf(buf, sizeof(buf), " (%u ms, %.0f dBm)", (unsigned) (now - this->test_last_send_ms_), rssi);
    std::string what = this->test_ == TEST_POLL ? "Interrogation réussie" : "Rejeu : le récepteur a répondu";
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
    ESP_LOGI(TAG, "émission interdite");
  }
}

bool TempcoProbe::prepare_test_(const char *what, uint32_t &from, uint32_t &to) {
  std::string err;
  if (this->tx_switch_ == nullptr || !this->tx_switch_->state)
    err = "activez d'abord « Autoriser l'émission »";
  else if (this->test_ != TEST_NONE)
    err = "un test est déjà en cours";
  else if (this->emitter_text_ == nullptr || !parse_id(this->emitter_text_->state, from))
    err = "ID émetteur invalide (8 caractères hexadécimaux, ex. F14F8B6C)";
  else if (this->target_text_ == nullptr || !parse_id(this->target_text_->state, to))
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

void TempcoProbe::test_tick_() {
  if (this->test_ == TEST_NONE)
    return;
  uint32_t now = millis();
  uint8_t max_sends = this->test_ == TEST_POLL ? POLL_SENDS : 1;
  if (this->test_sends_ < max_sends && (this->test_sends_ == 0 || now - this->test_last_send_ms_ >= 1000)) {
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
  else
    ESP_LOGI(TAG, "émis %s", hex_bytes(frame).c_str());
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
  if (this->result_sensor_ != nullptr)
    this->result_sensor_->publish_state(msg.size() > 250 ? msg.substr(0, 247) + "..." : msg);
}

void TempcoProbe::take_latest_link() {
  uint32_t from, to;
  if (!this->registry_.latest_link(from, to)) {
    this->set_result_("aucun échange entre deux appareils entendu pour l'instant");
    return;
  }
  if (this->emitter_text_ != nullptr)
    this->emitter_text_->publish_state(id_text(from));
  if (this->target_text_ != nullptr)
    this->target_text_->publish_state(id_text(to));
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

}  // namespace tempco_probe
}  // namespace esphome
