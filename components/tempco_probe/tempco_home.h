#pragma once

// Pure logic of the heating app (no ESPHome dependency, tested on a PC):
// the frame buffer the "Écoute" page reads, the rooms and device names saved
// on the module, the per-room history, and JSON helpers.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace esphome {
namespace tempco_probe {

// ---------------------------------------------------------------------------
// JSON

// The string between quotes, escaped (", \, control characters).
std::string json_str(const std::string &s);
// One decimal, '.' separator; "null" for NaN.
std::string json_num1(float v);

// ---------------------------------------------------------------------------
// Frames heard, for the "Écoute" page: a fixed ring, numbered from 1.

struct StoredFrame {
  uint32_t seq{0};
  uint32_t ms{0};
  int8_t rssi{0};
  int16_t foff_10hz{0};  // frequency offset in 10 Hz steps
  uint8_t len{0};
  uint8_t data[64]{};
};

class FrameRing {
 public:
  explicit FrameRing(size_t capacity) : buf_(capacity) {}
  void push(const std::vector<uint8_t> &p, uint32_t ms, float rssi, float foff_khz);
  uint32_t last_seq() const { return this->next_ - 1; }
  size_t size() const { return this->count_; }
  size_t capacity() const { return this->buf_.size(); }
  // Frames with seq > after, oldest first, at most max. `lost` when some of
  // them were already overwritten.
  std::vector<const StoredFrame *> since(uint32_t after, size_t max, bool &lost) const;

 protected:
  std::vector<StoredFrame> buf_;
  size_t head_{0};  // next slot to write
  size_t count_{0};
  uint32_t next_{1};
};

// ---------------------------------------------------------------------------
// Rooms and names, saved on the module (fixed-size, for the preferences).

static const size_t MAX_ROOMS = 12;
static const size_t MAX_NAMES = 24;
static const size_t NAME_LEN = 24;

struct RoomCfg {
  char name[NAME_LEN]{};
  uint16_t watts{0};
  uint32_t rx_id{0};  // the receiver (radiator)
  uint32_t tx_id{0};  // the remote it is paired to
};

// Temperatures chosen per room and per mode, in tenths of °C (the remote's
// rules): confort 5.5-30.0; eco 5.5-19.0 and at most confort - 0.5; hors gel
// 5.0-10.0. Steps of 0.5 °C.
enum TempSlot : uint8_t { SLOT_CONFORT = 0, SLOT_ECO = 1, SLOT_HORS_GEL = 2 };
struct RoomTemps {
  int16_t t[12][3];
};
void temps_default(RoomTemps &rt);
// The slot of a mode (0 confort, 3 eco, 2 hors gel, 1 arrêt -> hors gel), or -1.
int mode_slot(uint8_t mode);
// Stores `tenths` for the mode's slot, after the rules (confort lowered: eco
// follows); returns what is stored.
// `max_c10`: the room's maximum temperature (caps confort, and eco below it).
int16_t set_mode_temp(RoomTemps &rt, size_t room, uint8_t mode, int16_t tenths, int16_t max_c10 = 300);
int16_t mode_temp(const RoomTemps &rt, size_t room, uint8_t mode);

// Settings per room. The radiator's functions (caps) say what it supports:
// open-window detection and power limit (55, 70 or 100 %) go to it in each
// report only when ticked; without any, the module sends the short report of the
// bidirectional remote. The maximum temperature (5.5-30 °C) and the probe
// correction are applied by the module, for every radiator.
static const uint8_t CAP_WINDOW = 0x01;
static const uint8_t CAP_POWER = 0x02;
struct RoomOpts {
  int16_t max_c10{300};
  uint8_t power{100};
  uint8_t window{1};
  uint8_t caps{0};
  int8_t offset_c10{0};  // probe correction, -30..30 (added to the temperature shown)
};
struct RoomOptsStore {
  RoomOpts r[12]{};
};
// 55, 70 or 100: the remote's choices, the nearest one.
uint8_t power_step(int pct);
// Stores the maximum (rounded to 0.5, 5.5-30) and caps the room's confort and
// eco temperatures to it; returns what is stored.
int16_t set_max_temp(RoomTemps &rt, RoomOpts &o, size_t room, int16_t tenths);

// A receiver that no longer hears its master reports every minute instead of
// every 3 (its LED blinks fast), about 68 minutes after the last contact.
// Spontaneous reports only (not the answers to the module): frames less than
// 5 s apart are one report (it sends each three times).
class LinkWatch {
 public:
  void report(uint32_t now_ms, bool answer);
  bool lost() const { return this->lost_; }

 protected:
  uint32_t last_ms_{0};   // last spontaneous report
  uint32_t burst_ms_{0};  // last frame (any)
  uint8_t short_gaps_{0};
  bool lost_{false};
};

struct RoomsStore {
  uint8_t n{0};
  RoomCfg rooms[MAX_ROOMS]{};
};

struct NameEntry {
  uint32_t id{0};
  char name[NAME_LEN]{};
};

struct NamesStore {
  uint8_t n{0};
  NameEntry e[MAX_NAMES]{};
};

// Copies at most NAME_LEN-1 bytes, never cutting a UTF-8 character.
void copy_name(char *dst, const std::string &src);
// index < 0: add. Returns false when full or index out of range.
bool set_room(RoomsStore &s, int index, const std::string &name, uint16_t watts, uint32_t rx, uint32_t tx);
bool remove_room(RoomsStore &s, size_t index);
// Empty name: removes the entry. Returns false when full.
bool set_name(NamesStore &s, uint32_t id, const std::string &name);
std::string get_name(const NamesStore &s, uint32_t id);

// ---------------------------------------------------------------------------
// History: one sample per room every few minutes, in a shared ring.

static const int16_t NO_TEMP = INT16_MIN;

struct Sample {
  uint32_t minute{0};  // minutes since boot
  uint8_t room{0};
  uint8_t mode{0xff};
  uint8_t power{0xff};    // % of heating, 0xff unknown
  int16_t temp{NO_TEMP};  // 0.1 C
  int16_t set{NO_TEMP};   // 0.1 C
};

class History {
 public:
  explicit History(size_t capacity) : buf_(capacity) {}
  void add(const Sample &s);
  // Samples of `room` (all rooms if < 0) with minute >= from, oldest first.
  std::vector<Sample> query(int room, uint32_t from_minute) const;
  size_t size() const { return this->count_; }
  size_t capacity() const { return this->buf_.size(); }
  // Forgets a room's samples (room removed) and shifts the higher indexes down.
  void drop_room(uint8_t room);
  // For saving in flash: the samples oldest first, 12 bytes each, after a
  // 6-byte header (magic "TH", version, count). load() returns false and keeps
  // nothing on a bad blob.
  std::vector<uint8_t> serialize() const;
  bool load(const uint8_t *data, size_t len);

 protected:
  std::vector<Sample> buf_;
  size_t head_{0};
  size_t count_{0};
};

// Alerts of a room. silent: the radiator was heard but not for `silent_ms`, or
// never heard after the module has been up that long. cold: its last reported
// temperature (still fresh) is below the threshold.
struct RoomAlert {
  bool silent{false};
  bool cold{false};
  bool lost{false};  // the radiator signals a lost link (LinkWatch)
};
RoomAlert room_alert(bool configured, bool heard, uint32_t age_ms, bool has_temp, float temp_c, float cold_c,
                     uint32_t uptime_ms, uint32_t silent_ms);

struct Stats {
  bool has_temp{false};
  float min_c{0}, max_c{0};
  float heat_hours{0};  // full-power equivalent
  float heat_share{0};  // 0..1 of the samples with heating
  float kwh{0};
};
// Each sample stands for `interval_min` minutes.
Stats room_stats(const std::vector<Sample> &samples, uint16_t interval_min, uint16_t watts);

}  // namespace tempco_probe
}  // namespace esphome
