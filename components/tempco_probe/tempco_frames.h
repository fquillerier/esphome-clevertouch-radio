#pragma once

// Pure logic of the listening tool (no ESPHome dependency), so that it can be
// tested on a PC: CRC, decoding of the frames in readable French, and the list
// of the devices and exchanges heard.
//
// A frame "p" is always [len, payload ..., crc lo, crc hi], the length byte
// first, like in docs/PROTOCOL.md. The E3 layout is
//   len | sender (4) | c6 | receiver (4) | tags ... | CRC16/MODBUS (LE)

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace esphome {
namespace tempco_probe {

uint16_t crc16(const std::vector<uint8_t> &d, size_t from, size_t to);
uint32_t get_u32(const std::vector<uint8_t> &p, size_t i);
// At least 13 bytes and the constant c6 byte at its place.
bool is_e3_layout(const std::vector<uint8_t> &p);
// The CRC at the end of the frame matches (CRC16/MODBUS of everything between
// the length byte and the CRC).
bool app_crc_ok(const std::vector<uint8_t> &p);
// Broadcast addresses of the pairing beacons and of unpaired devices.
bool is_broadcast(uint32_t id);
std::string hex_bytes(const std::vector<uint8_t> &p);
std::string id_text(uint32_t id);
// "1A2B3C4D" or "1a2b3c4d" -> value. False if not exactly 8 hex digits.
bool parse_id(const std::string &s, uint32_t &out);
// 0.1 degree Fahrenheit (the radio's unit) to degrees Celsius.
float f10_to_c(int tenths_f);
// "20,4" (French decimal comma, one decimal).
std::string c_text(float c);
const char *mode_name(uint8_t mode);
const char *cmd_name(uint8_t cmd);
// From the command byte on: "4b=02b0 8a=024503 ..." (tag rules of PROTOCOL.md).
std::string tags_text(const std::vector<uint8_t> &p);

// What a frame says, as far as it is understood.
struct Decoded {
  bool e3{false};
  bool crc_ok{false};
  uint32_t from{0}, to{0};
  uint8_t cmd{0};
  bool has_room{false};
  float room_c{0};
  bool has_setpoint{false};
  float setpoint_c{0};
  uint8_t mode{0};
  bool has_power{false};
  uint8_t power_pct{0};
  bool changed_on_device{false};
  bool has_clock{false};
  uint8_t hh{0}, mm{0}, ss{0};
  // Deco/Delta receivers (df reports): seconds of heating, a 16-bit counter.
  bool has_heat_s{false};
  uint16_t heat_s{0};
  // Deco/Delta receivers: "df 00 xx ff 40", bit 0 of ff = heating now.
  bool has_heating{false};
  bool heating{false};
  // Deco/Delta remotes (8d from a d0 sender): "e1 00 pp 00 00", the power limit
  // chosen in the advanced settings (55, 70 or 100 %), and "bb ww 00 00", bit 0
  // of ww = open-window detection on.
  bool has_limit{false};
  uint8_t limit_pct{0};
  bool has_window{false};
  bool window{false};
};
Decoded decode(const std::vector<uint8_t> &p);
// One line in French, e.g.
// "F11A6571 -> F14F8B6C rapport d'état : pièce 20,4 °C, consigne 14,5 °C (réduit), puissance 0 %"
std::string describe(const std::vector<uint8_t> &p);

// Poll ("report now") from `from` to `to`, ready for the radio driver: without
// the length byte (the driver adds it), with the CRC.
std::vector<uint8_t> build_poll(uint32_t from, uint32_t to);
// Pairing (docs/PROTOCOL.md, Pairing), same conventions (no length byte, with
// the CRC). Beacon n: odd "ctrl -> f1 10 00 n", even "d0.. -> d0 00 00 n".
std::vector<uint8_t> build_beacon(uint32_t ctrl, uint8_t n);
// Pairing call of the Deco/Delta remotes, once a second while pairing:
// "<from> c6 d0000000 00 00" (a receiver in pairing mode answers "00 00").
std::vector<uint8_t> build_call(uint32_t from);
// The controller's answer to a join request (00 00) from `radiator`.
std::vector<uint8_t> build_accept(uint32_t ctrl, uint32_t radiator);
// Tenths of °F (the protocol's unit) from °C, rounded.
uint16_t c_to_f10(float c);
// A remote's report (8d), rebuilt from `tmpl` (a heard frame, with its length
// byte) for `from` -> `to` with a new setpoint and mode in its 8a/94 tag. Same
// conventions as build_poll (no length byte, with the CRC). False if `tmpl` is
// not a valid E3 frame with such a tag.
bool build_command(const std::vector<uint8_t> &tmpl, uint32_t from, uint32_t to, uint16_t f10, uint8_t mode,
                   std::vector<uint8_t> &out);
// A remote's report (8d) for a Deco/Delta receiver, like the bidirectional
// remote: "8d 00 01 aa 4b <room> 8a <setpoint> <mode> 8e 0a 24 17", aa = 04 in
// the programme modes. The 01 asks the receiver to answer with its state (df);
// the remote's periodic reports (every few minutes, keeping the link alive) have
// 00 there: ask = false.
std::vector<uint8_t> build_report(uint32_t from, uint32_t to, uint16_t room_f10, uint16_t set_f10, uint8_t mode,
                                  bool ask = true);
// The same report in the layout of the remote with advanced settings (5B ECOD):
// "8d 00 01 04 8a <setpoint> <mode> 4b <room> 3b 00 8e 0a 24 5f 45 00 00
// e1 00 <power %> 00 00 0e 00 bb <80|81> 00 00", carrying the power limit and
// the open-window detection (81: on).
// `kind`: last byte of tag 8e, the kind of remote. 5f = the 5B ECOD (one-way):
// a receiver paired to it stops sending its reports (seen on 14/12/2026);
// 17 = the bidirectional remote, whose receiver reports every 3 min. The module
// needs the reports: 17 by default.
std::vector<uint8_t> build_report_full(uint32_t from, uint32_t to, uint16_t room_f10, uint16_t set_f10, uint8_t mode,
                                       bool ask, uint8_t power_pct, bool window, uint8_t kind = 0x17);
// The same layout with optional tags: power < 0 leaves out e1, window < 0
// leaves out bb, boost_min < 0 leaves out "5b 00 <minutes>" (the timer of the
// boost: mode 04, seen with 29 and 10 min on 14/12/2026).
std::vector<uint8_t> build_report_opts(uint32_t from, uint32_t to, uint16_t room_f10, uint16_t set_f10, uint8_t mode,
                                       bool ask, int power_pct, int window, int boost_min, uint8_t kind = 0x17);
// A controller ID in the E3's range, from the last two MAC bytes
// (radiators ignore some IDs; f14fxxxx is accepted).
uint32_t controller_id_from_mac(uint8_t mac4, uint8_t mac5);

// Devices and exchanges heard since boot.
class Registry {
 public:
  void add(const std::vector<uint8_t> &p, float rssi, float foff_khz, uint32_t now_ms);
  // Short summary for a text sensor (kept under max_len characters).
  std::string summary(uint32_t now_ms, size_t max_len = 255) const;
  // Detailed lines for the log, one per device, then one per exchange.
  std::vector<std::string> details(uint32_t now_ms) const;
  // Last frame (with its length byte) sent from `from` to `to`, nullptr if none.
  const std::vector<uint8_t> *last_frame(uint32_t from, uint32_t to) const;
  // Last ms a valid frame from `id` was heard, 0 if never.
  uint32_t last_heard(uint32_t id) const;
  // The most recent exchange between two devices (not a broadcast).
  bool latest_link(uint32_t &from, uint32_t &to) const;
  uint32_t valid_frames() const { return this->valid_; }
  uint32_t other_frames() const { return this->other_; }
  const std::string &last_other() const { return this->last_other_; }

 public:
  struct Dev {
    uint32_t count{0};
    uint32_t last_ms{0};
    uint32_t last_to{0};
    float rssi{0};
    float foff_sum{0};
    uint32_t foff_n{0};
    uint8_t cmds[6]{};
    uint8_t n_cmds{0};
    bool has_room{false};
    float room_c{0};
    bool has_setpoint{false};
    float setpoint_c{0};
    uint8_t mode{0};
    bool has_power{false};
    uint8_t power{0};
    // Last time the setpoint, mode or power was reported by the device itself.
    uint32_t state_ms{0};
    // Heating-seconds counter (Deco/Delta): power = its rise over the time.
    bool has_heat{false};
    uint16_t heat_s{0};
    uint32_t heat_ms{0};
    bool has_heating{false};
    bool heating{false};
  };
  const std::map<uint32_t, Dev> &devices() const { return this->devs_; }

 protected:
  struct Link {
    uint32_t count{0};
    uint32_t last_ms{0};
    std::vector<uint8_t> last;
  };
  std::map<uint32_t, Dev> devs_;
  std::map<uint64_t, Link> links_;
  uint32_t valid_{0};
  uint32_t other_{0};
  std::string last_other_;
};

}  // namespace tempco_probe
}  // namespace esphome
