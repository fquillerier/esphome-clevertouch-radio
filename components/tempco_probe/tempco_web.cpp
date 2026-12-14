#include "tempco_web.h"

#include <cctype>
#include <cstdlib>

#include "esphome/core/application.h"
#include "esphome/core/defines.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#ifdef USE_WIFI
#include "esphome/components/wifi/wifi_component.h"
#endif
#ifdef USE_API
#include "esphome/components/api/api_server.h"
#endif
#ifdef USE_ESP32
#include <esp_system.h>
#endif

namespace esphome {
namespace tempco_probe {

static const char *const TAG = "tempco_web";

// "1.2.10" > "1.2.9": numeric parts, left to right.
static bool newer(const std::string &a, const std::string &b) {
  size_t i = 0, j = 0;
  while (i < a.size() || j < b.size()) {
    long x = 0, y = 0;
    while (i < a.size() && a[i] != '.')
      x = x * 10 + (isdigit((unsigned char) a[i]) ? a[i] - '0' : 0), i++;
    while (j < b.size() && b[j] != '.')
      y = y * 10 + (isdigit((unsigned char) b[j]) ? b[j] - '0' : 0), j++;
    if (x != y)
      return x > y;
    i++;
    j++;
  }
  return false;
}

void TempcoWeb::loop() {
#ifdef USE_UPDATE
  // Automatic install: once a newer version is known, 3 min after boot at the
  // earliest, checked every minute.
  uint32_t now = millis();
  if (!this->auto_ || this->update_ == nullptr || now < 180000 || now - this->auto_last_ms_ < 60000)
    return;
  this->auto_last_ms_ = now;
  const auto &u = this->update_->update_info;
  if (this->update_->state == update::UPDATE_STATE_AVAILABLE && newer(u.latest_version, u.current_version)) {
    ESP_LOGI(TAG, "mise à jour automatique : %s -> %s", u.current_version.c_str(), u.latest_version.c_str());
    this->update_->perform(false);
  }
#endif
}

void TempcoWeb::install_version_(const std::string &tag) {
#ifdef TEMPCO_OTA_HTTP
  if (this->ota_ == nullptr || this->installing_version_)
    return;
  std::string base = std::string("https://github.com/") + this->repo_ + "/releases/download/" + tag + "/";
  this->installing_version_ = true;
  this->install_error_.clear();
  // A chosen version stays: no automatic install back to the latest one.
  this->auto_ = false;
  this->auto_pref_.save(&this->auto_);
  this->ota_->set_md5("");
  this->ota_->set_md5_url(base + "ecoute-radiateurs-mise-a-jour.md5");
  this->ota_->set_url(base + "ecoute-radiateurs-mise-a-jour.bin");
  ESP_LOGI(TAG, "installation de la version %s", tag.c_str());
  this->ota_->flash();
  // Back here only if it failed (success restarts the module).
  this->installing_version_ = false;
  this->install_error_ = "l'installation de " + tag + " a échoué (voir le journal)";
#endif
}

void TempcoWeb::setup() {
  this->auto_pref_ = global_preferences->make_preference<bool>(fnv1_hash("tempco_maj_auto"));
  if (!this->auto_pref_.load(&this->auto_))
    this->auto_ = true;
#ifdef ESPHOME_PROJECT_VERSION
  this->probe_->set_version(ESPHOME_PROJECT_VERSION);
#endif
  // Password set in the app: protects the app, its API and /update (firmware).
  if (this->probe_->auth_set()) {
    this->base_->set_auth_username(this->probe_->auth_user());
    this->base_->set_auth_password(this->probe_->auth_pass());
  }
  this->base_->init();
  this->base_->add_handler(this);
}

void TempcoWeb::dump_config() {
  ESP_LOGCONFIG(TAG, "Application web du chauffage : page %u octets (gzip)", (unsigned) this->app_len_);
}

bool TempcoWeb::canHandle(AsyncWebServerRequest *request) const {
  char buf[AsyncWebServerRequest::URL_BUF_SIZE];
  StringRef url = request->url_to(buf);
  if (url == "/" || url == "/index.html")
    return true;
  return url.size() > 5 && strncmp(url.c_str(), "/api/", 5) == 0;
}

void TempcoWeb::send_json_(AsyncWebServerRequest *request, const std::string &body) {
  auto *res = request->beginResponse(200, "application/json", body);
  res->addHeader("Cache-Control", "no-store");
  request->send(res);
}

std::string TempcoWeb::module_json_() {
  std::string j =
      "{\"name\":" + json_str(std::string(App.get_name().c_str())) + ",\"uptime\":" + std::to_string(millis() / 1000);
#ifdef USE_ESP32
  j += ",\"heap\":" + std::to_string(esp_get_free_heap_size());
#endif
#ifdef USE_WIFI
  auto *w = wifi::global_wifi_component;
  if (w != nullptr && w->is_connected()) {
    char ssid[wifi::SSID_BUFFER_SIZE];
    w->wifi_ssid_to(ssid);
    char ip[network::IP_ADDRESS_BUFFER_SIZE] = "";
    auto ips = w->get_ip_addresses();
    if (ips[0].is_set())
      ips[0].str_to(ip);
    j += ",\"wifi\":{\"ssid\":" + json_str(ssid) + ",\"rssi\":" + std::to_string(w->wifi_rssi()) +
         ",\"ip\":" + json_str(ip) + "}";
  } else {
    j += ",\"wifi\":null";
  }
  char mac[MAC_ADDRESS_PRETTY_BUFFER_SIZE];
  j += ",\"mac\":" + json_str(get_mac_address_pretty_into_buffer(mac));
#endif
#ifdef USE_API
  j += std::string(",\"ha\":") +
       (api::global_api_server != nullptr && api::global_api_server->is_connected() ? "true" : "false");
#else
  j += ",\"ha\":null";
#endif
#ifdef USE_UPDATE
  if (this->update_ != nullptr) {
    const auto &u = this->update_->update_info;
    char prog[8];
    snprintf(prog, sizeof(prog), "%.0f", u.has_progress ? u.progress : 0.0f);
    j += ",\"maj\":{\"etat\":" + std::to_string((int) this->update_->state) +
         ",\"actuelle\":" + json_str(u.current_version) + ",\"derniere\":" + json_str(u.latest_version) +
         ",\"resume\":" + json_str(u.summary) + ",\"lien\":" + json_str(u.release_url) + ",\"progression\":" + prog +
         ",\"auto\":" + (this->auto_ ? "true" : "false") + ",\"depot\":" + json_str(this->repo_) + ",\"choix\":" +
#ifdef TEMPCO_OTA_HTTP
         std::string(this->ota_ != nullptr ? "true" : "false") +
#else
         std::string("false") +
#endif
         ",\"erreur\":" + json_str(this->install_error_) + "}";
  }
#endif
  return j + "}";
}

static uint32_t parse_hex_id(const std::string &s) {
  uint32_t id = 0;
  return parse_id(s, id) ? id : 0;
}

void TempcoWeb::handleRequest(AsyncWebServerRequest *request) {
  char buf[AsyncWebServerRequest::URL_BUF_SIZE];
  StringRef url = request->url_to(buf);
  if (url == "/" || url == "/index.html") {
    auto *res = request->beginResponse(200, "text/html", this->app_gz_, this->app_len_);
    res->addHeader("Content-Encoding", "gzip");
    res->addHeader("Cache-Control", "no-cache");
    request->send(res);
    return;
  }
  if (url == "/api/etat") {
    std::string s = this->probe_->json_state();
    s.pop_back();  // the closing brace
    this->send_json_(request, s + ",\"module\":" + this->module_json_() + "}");
    return;
  }
  if (url == "/api/trames") {
    uint32_t after = (uint32_t) strtoul(request->arg("depuis").c_str(), nullptr, 10);
    this->send_json_(request, this->probe_->json_frames(after));
    return;
  }
  if (url == "/api/historique") {
    std::string p = request->arg("piece");
    int room = p.empty() ? -1 : atoi(p.c_str());
    int hours = atoi(request->arg("heures").c_str());
    if (hours <= 0 || hours > 24 * 31)
      hours = 24;
    this->send_json_(request, this->probe_->json_history(room, (uint32_t) hours));
    return;
  }
  if (url == "/api/action" && request->method() == HTTP_POST) {
    this->handle_action_(request);
    return;
  }
  if (url == "/api/wifi" && request->method() == HTTP_POST) {
    this->handle_wifi_(request);
    return;
  }
  request->send(404, "application/json", "{\"ok\":false,\"error\":\"inconnu\"}");
}

// Everything that changes something runs in the main loop (defer), like the
// radio and the entities; the answer only says it was accepted.
void TempcoWeb::handle_action_(AsyncWebServerRequest *request) {
  TempcoProbe *p = this->probe_;
  std::string err;
  if (request->hasArg("preset")) {
    size_t i = (size_t) atoi(request->arg("preset").c_str());
    this->defer([p, i]() { p->select_preset(i); });
  }
  if (request->hasArg("crc")) {
    bool on = request->arg("crc") == "1";
    this->defer([p, on]() { p->set_crc(on); });
  }
  if (request->hasArg("tx")) {
    bool on = request->arg("tx") == "1";
    this->defer([p, on]() { p->set_tx(on); });
  }
  if (request->hasArg("emetteur") || request->hasArg("recepteur")) {
    std::string e = request->arg("emetteur"), r = request->arg("recepteur");
    this->defer([p, e, r]() { p->set_ids(e, r); });
  }
  if (request->hasArg("reprendre"))
    this->defer([p]() { p->take_latest_link(); });
  if (request->hasArg("interroger"))
    this->defer([p]() { p->start_poll(); });
  if (request->hasArg("rejouer"))
    this->defer([p]() { p->start_replay(); });
  if (request->hasArg("maj_auto")) {
    this->auto_ = request->arg("maj_auto") == "1";
    this->auto_pref_.save(&this->auto_);
  }
  if (request->hasArg("maj_version")) {
    std::string tag = request->arg("maj_version");
    bool ok = tag.size() >= 2 && tag.size() <= 16 && tag[0] == 'v';
    for (char c : tag)
      ok &= isalnum((unsigned char) c) || c == '.' || c == '-';
    if (!ok)
      err = "version invalide";
    else
      this->defer([this, tag]() { this->install_version_(tag); });
  }
#ifdef USE_UPDATE
  if (request->hasArg("maj") && this->update_ != nullptr) {
    bool install = request->arg("maj") == "installer";
    auto *u = this->update_;
    this->defer([u, install]() {
      if (!install)
        u->check();
      else if (u->state == update::UPDATE_STATE_AVAILABLE)
        u->perform(false);
    });
  }
#endif
  if (request->hasArg("piece_cmd")) {
    std::string c = request->arg("c");
    err = p->room_command((size_t) atoi(request->arg("piece_cmd").c_str()), (uint8_t) atoi(request->arg("m").c_str()),
                          c.empty() ? -1.0f : (float) atof(c.c_str()));
  }
  if (request->hasArg("maison"))
    err = p->house_command((uint8_t) atoi(request->arg("maison").c_str()));
  if (request->hasArg("consigne")) {
    float c = atof(request->arg("consigne").c_str());
    uint8_t m = (uint8_t) atoi(request->arg("mode").c_str());
    this->defer([p, c, m]() { p->start_command(c, m); });
  }
  if (request->hasArg("appairer")) {
    bool on = request->arg("appairer") == "1";
    this->defer([p, on]() {
      if (on)
        p->start_pairing();
      else
        p->cancel_pairing("annulé depuis l'application");
    });
  }
  if (request->hasArg("recap"))
    this->defer([p]() { p->log_summary(); });
  if (request->hasArg("nom_id")) {
    uint32_t id = parse_hex_id(request->arg("nom_id"));
    std::string name = request->arg("nom");
    if (id == 0)
      err = "identifiant invalide";
    else
      this->defer([p, id, name]() { p->set_device_name(id, name); });
  }
  if (request->hasArg("piece")) {
    int index = atoi(request->arg("piece").c_str());
    std::string name = request->arg("p_nom");
    int watts = atoi(request->arg("p_w").c_str());
    std::string rx_s = request->arg("p_rx"), tx_s = request->arg("p_tx");
    uint32_t rx = parse_hex_id(rx_s), tx = parse_hex_id(tx_s);
    if (name.empty())
      err = "nom de pièce vide";
    else if (watts < 0 || watts > 5000)
      err = "puissance entre 0 et 5000 W";
    else if ((!rx_s.empty() && rx == 0) || (!tx_s.empty() && tx == 0))
      err = "identifiant invalide (8 caractères hexadécimaux)";
    else {
      bool cw = request->arg("p_cw") == "1", cp = request->arg("p_cp") == "1";
      float off = (float) atof(request->arg("p_off").c_str());
      this->defer([p, index, name, watts, rx, tx, cw, cp, off]() {
        if (p->save_room(index, name, (uint16_t) watts, rx, tx))
          p->set_room_caps(index < 0 ? p->room_count() - 1 : (size_t) index, cw, cp, off);
      });
    }
  }
  if (request->hasArg("suppr_piece")) {
    size_t i = (size_t) atoi(request->arg("suppr_piece").c_str());
    this->defer([p, i]() { p->delete_room(i); });
  }
  if (request->hasArg("titre")) {
    std::string t = request->arg("titre");
    this->defer([p, t]() { p->set_title(t); });
  }
  if (request->hasArg("releve")) {
    int m = atoi(request->arg("releve").c_str());
    this->defer([p, m]() { p->set_sample_interval((uint16_t) m); });
  }
  if (request->hasArg("mdp")) {
    std::string pw = request->arg("mdp");
    if (pw.size() < 8 || pw.size() > 32) {
      err = "mot de passe de 8 à 32 caractères";
    } else {
      auto *base = this->base_;
      this->defer([p, pw, base]() {
        if (p->set_web_password(pw)) {
          base->set_auth_username(p->auth_user());
          base->set_auth_password(p->auth_pass());
        }
      });
    }
  }
  if (request->hasArg("piece_opts")) {
    std::string w = request->arg("win");
    err = p->set_room_opts((size_t) atoi(request->arg("piece_opts").c_str()), (float) atof(request->arg("max").c_str()),
                           atoi(request->arg("pw").c_str()), w == "1");
  }
  if (request->hasArg("interroger_piece"))
    err = p->room_poll((size_t) atoi(request->arg("interroger_piece").c_str()));
  if (request->hasArg("accueil"))
    p->set_layout(request->arg("ordre").c_str(), (uint16_t) atoi(request->arg("masque").c_str()),
                  (uint8_t) atoi(request->arg("elems").c_str()));
  if (request->hasArg("boost"))
    err = p->room_boost((size_t) atoi(request->arg("boost").c_str()), atoi(request->arg("min").c_str()));
  if (request->hasArg("test_sonde"))
    err = p->test_room_temp((size_t) atoi(request->arg("test_sonde").c_str()), (float) atof(request->arg("t").c_str()));
  if (request->hasArg("nouvelles")) {
    int m = atoi(request->arg("nouvelles").c_str());
    if (m < 0 || m > 60)
      err = "entre 0 et 60 minutes";
    else
      p->set_keepalive_min((uint8_t) m);
  }
  if (request->hasArg("seuil")) {
    float c = strtof(request->arg("seuil").c_str(), nullptr);
    this->defer([p, c]() { p->set_cold_threshold(c); });
  }
  if (request->hasArg("mq_host")) {
    std::string host = request->arg("mq_host"), user = request->arg("mq_user"), pass = request->arg("mq_pass");
    int port = atoi(request->arg("mq_port").c_str());
    bool on = request->arg("mq_on") == "1", keep = request->arg("mq_keep") == "1";
    if (port <= 0 || port > 65535)
      err = "port invalide";
    else if (on && host.empty())
      err = "adresse du serveur manquante";
    else if (host.size() > 63 || user.size() > 32 || pass.size() > 64)
      err = "adresse, utilisateur ou mot de passe trop long";
    else
      this->defer([this, p, on, host, port, user, pass, keep]() {
        if (p->save_mqtt(on, host, (uint16_t) port, user, pass, keep)) {
          ESP_LOGW(TAG, "réglages MQTT changés : redémarrage");
          this->set_timeout(1000, []() { App.safe_reboot(); });
        }
      });
  }
  if (request->hasArg("redemarrer")) {
    ESP_LOGW(TAG, "redémarrage demandé depuis l'application");
    this->defer([this, p]() {
      p->save_history_now();
      this->set_timeout(800, []() { App.safe_reboot(); });
    });
  }
  if (err.empty())
    this->send_json_(request, "{\"ok\":true}");
  else
    this->send_json_(request, "{\"ok\":false,\"error\":" + json_str(err) + "}");
}

void TempcoWeb::handle_wifi_(AsyncWebServerRequest *request) {
#ifdef USE_WIFI
  std::string ssid = request->arg("ssid"), psk = request->arg("psk");
  if (ssid.empty() || ssid.size() > 32 || psk.size() > 64) {
    this->send_json_(request, "{\"ok\":false,\"error\":\"nom de réseau ou mot de passe invalide\"}");
    return;
  }
  ESP_LOGI(TAG, "changement de réseau Wi-Fi demandé : %s", ssid.c_str());
  this->defer([ssid, psk]() { wifi::global_wifi_component->save_wifi_sta(ssid, psk); });
  this->send_json_(request, "{\"ok\":true}");
#else
  this->send_json_(request, "{\"ok\":false,\"error\":\"pas de Wi-Fi\"}");
#endif
}

}  // namespace tempco_probe
}  // namespace esphome
