#pragma once

// The heating app's web server: the page at "/" and its JSON API under
// "/api/". Firmware updates go through ESPHome's own "/update" (ota web_server).
//
//   GET  /                       the app (gzip)
//   GET  /api/etat               state: rooms, devices heard, radio, tests, module
//   GET  /api/trames?depuis=N    frames heard after sequence number N
//   GET  /api/historique?piece=I&heures=H
//   POST /api/action?...         changes, carried out in the main loop
//   POST /api/wifi?ssid=&psk=    joins another Wi-Fi network

#include <string>

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#ifdef USE_UPDATE
#include "esphome/components/update/update_entity.h"
#endif
#ifdef TEMPCO_OTA_HTTP
#include "esphome/components/http_request/ota/ota_http_request.h"
#endif
#include "esphome/core/preferences.h"
#include "esphome/components/web_server_base/web_server_base.h"

#include "tempco_probe.h"

namespace esphome {
namespace tempco_probe {

class TempcoWeb : public Component, public AsyncWebHandler {
 public:
  explicit TempcoWeb(web_server_base::WebServerBase *base) : base_(base) {}
  void set_probe(TempcoProbe *p) { this->probe_ = p; }
#ifdef USE_UPDATE
  // Online update (http_request update platform): checked and installed from the app.
  void set_update(update::UpdateEntity *u) { this->update_ = u; }
#endif
#ifdef TEMPCO_OTA_HTTP
  // Installs a chosen version (older ones too) from the GitHub releases.
  void set_ota(http_request::OtaHttpRequestComponent *o) { this->ota_ = o; }
#endif
  void set_repo(const char *repo) { this->repo_ = repo; }
  void loop() override;
  void set_app(const uint8_t *gz, size_t len) {
    this->app_gz_ = gz;
    this->app_len_ = len;
  }

  void setup() override;
  void dump_config() override;
  // After Wi-Fi is set up, like ESPHome's web_server.
  float get_setup_priority() const override { return setup_priority::WIFI - 1.0f; }

  bool canHandle(AsyncWebServerRequest *request) const override;
  void handleRequest(AsyncWebServerRequest *request) override;

 protected:
  void send_json_(AsyncWebServerRequest *request, const std::string &body);
  void handle_action_(AsyncWebServerRequest *request);
  void handle_wifi_(AsyncWebServerRequest *request);
  std::string module_json_();

  web_server_base::WebServerBase *base_;
  TempcoProbe *probe_{nullptr};
  const uint8_t *app_gz_{nullptr};
  size_t app_len_{0};
#ifdef USE_UPDATE
  update::UpdateEntity *update_{nullptr};
#endif
#ifdef TEMPCO_OTA_HTTP
  http_request::OtaHttpRequestComponent *ota_{nullptr};
#endif
  const char *repo_{""};
  // Installs new versions by itself (on by default; off after choosing a version).
  bool auto_{true};
  ESPPreferenceObject auto_pref_;
  uint32_t auto_last_ms_{0};
  bool installing_version_{false};
  std::string install_error_;
  void install_version_(const std::string &tag);
};

}  // namespace tempco_probe
}  // namespace esphome
