#include "tempco_home.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace esphome {
namespace tempco_probe {

std::string json_str(const std::string &s) {
  std::string out = "\"";
  char buf[8];
  for (unsigned char ch : s) {
    if (ch == '"' || ch == '\\') {
      out += '\\';
      out += (char) ch;
    } else if (ch < 0x20) {
      snprintf(buf, sizeof(buf), "\\u%04x", ch);
      out += buf;
    } else {
      out += (char) ch;
    }
  }
  return out + "\"";
}

std::string json_num1(float v) {
  if (std::isnan(v))
    return "null";
  char buf[16];
  snprintf(buf, sizeof(buf), "%.1f", v);
  return buf;
}

// ---------------------------------------------------------------------------

void FrameRing::push(const std::vector<uint8_t> &p, uint32_t ms, float rssi, float foff_khz) {
  StoredFrame &f = this->buf_[this->head_];
  f.seq = this->next_++;
  f.ms = ms;
  f.rssi = (int8_t) (rssi < -128 ? -128 : rssi > 127 ? 127 : rssi);
  float o = foff_khz * 100.0f;
  f.foff_10hz = (int16_t) (o < -32000 ? -32000 : o > 32000 ? 32000 : o);
  f.len = (uint8_t) (p.size() > sizeof(f.data) ? sizeof(f.data) : p.size());
  memcpy(f.data, p.data(), f.len);
  this->head_ = (this->head_ + 1) % this->buf_.size();
  if (this->count_ < this->buf_.size())
    this->count_++;
}

std::vector<const StoredFrame *> FrameRing::since(uint32_t after, size_t max, bool &lost) const {
  std::vector<const StoredFrame *> out;
  lost = false;
  if (this->count_ == 0)
    return out;
  size_t start = (this->head_ + this->buf_.size() - this->count_) % this->buf_.size();
  uint32_t oldest = this->buf_[start].seq;
  if (after + 1 < oldest && after != 0)
    lost = true;
  for (size_t k = 0; k < this->count_ && out.size() < max; k++) {
    const StoredFrame &f = this->buf_[(start + k) % this->buf_.size()];
    if (f.seq > after)
      out.push_back(&f);
  }
  return out;
}

// ---------------------------------------------------------------------------

void copy_name(char *dst, const std::string &src) {
  size_t n = src.size() < NAME_LEN - 1 ? src.size() : NAME_LEN - 1;
  // Don't cut a UTF-8 character: back off over continuation bytes.
  if (n < src.size())
    while (n > 0 && ((unsigned char) src[n] & 0xc0) == 0x80)
      n--;
  memcpy(dst, src.data(), n);
  memset(dst + n, 0, NAME_LEN - n);
}

bool set_room(RoomsStore &s, int index, const std::string &name, uint16_t watts, uint32_t rx, uint32_t tx) {
  RoomCfg *r;
  if (index < 0) {
    if (s.n >= MAX_ROOMS)
      return false;
    r = &s.rooms[s.n++];
  } else {
    if ((size_t) index >= s.n)
      return false;
    r = &s.rooms[index];
  }
  copy_name(r->name, name);
  r->watts = watts;
  r->rx_id = rx;
  r->tx_id = tx;
  return true;
}

bool remove_room(RoomsStore &s, size_t index) {
  if (index >= s.n)
    return false;
  for (size_t i = index; i + 1 < s.n; i++)
    s.rooms[i] = s.rooms[i + 1];
  s.rooms[--s.n] = RoomCfg{};
  return true;
}

bool set_name(NamesStore &s, uint32_t id, const std::string &name) {
  for (size_t i = 0; i < s.n; i++) {
    if (s.e[i].id != id)
      continue;
    if (name.empty()) {
      for (size_t k = i; k + 1 < s.n; k++)
        s.e[k] = s.e[k + 1];
      s.e[--s.n] = NameEntry{};
    } else {
      copy_name(s.e[i].name, name);
    }
    return true;
  }
  if (name.empty())
    return true;
  if (s.n >= MAX_NAMES)
    return false;
  s.e[s.n].id = id;
  copy_name(s.e[s.n].name, name);
  s.n++;
  return true;
}

std::string get_name(const NamesStore &s, uint32_t id) {
  for (size_t i = 0; i < s.n; i++)
    if (s.e[i].id == id)
      return std::string(s.e[i].name, strnlen(s.e[i].name, NAME_LEN));
  return "";
}

// ---------------------------------------------------------------------------

void History::add(const Sample &s) {
  this->buf_[this->head_] = s;
  this->head_ = (this->head_ + 1) % this->buf_.size();
  if (this->count_ < this->buf_.size())
    this->count_++;
}

std::vector<Sample> History::query(int room, uint32_t from_minute) const {
  std::vector<Sample> out;
  size_t start = (this->head_ + this->buf_.size() - this->count_) % this->buf_.size();
  for (size_t k = 0; k < this->count_; k++) {
    const Sample &s = this->buf_[(start + k) % this->buf_.size()];
    if ((room < 0 || s.room == room) && s.minute >= from_minute)
      out.push_back(s);
  }
  return out;
}

void History::drop_room(uint8_t room) {
  std::vector<Sample> keep = this->query(-1, 0);
  this->head_ = 0;
  this->count_ = 0;
  for (Sample s : keep) {
    if (s.room == room)
      continue;
    if (s.room > room)
      s.room--;
    this->add(s);
  }
}

std::vector<uint8_t> History::serialize() const {
  std::vector<Sample> all = this->query(-1, 0);
  std::vector<uint8_t> out;
  out.reserve(6 + all.size() * 12);
  out.insert(out.end(), {'T', 'H', 1, 0, (uint8_t) (all.size() & 0xff), (uint8_t) (all.size() >> 8)});
  for (const Sample &s : all) {
    for (int sh = 0; sh < 32; sh += 8)
      out.push_back((uint8_t) (s.minute >> sh));
    out.push_back(s.room);
    out.push_back(s.mode);
    out.push_back(s.power);
    out.push_back(0);
    out.push_back((uint8_t) (s.temp & 0xff));
    out.push_back((uint8_t) ((uint16_t) s.temp >> 8));
    out.push_back((uint8_t) (s.set & 0xff));
    out.push_back((uint8_t) ((uint16_t) s.set >> 8));
  }
  return out;
}

bool History::load(const uint8_t *data, size_t len) {
  if (len < 6 || data[0] != 'T' || data[1] != 'H' || data[2] != 1)
    return false;
  size_t n = data[4] | data[5] << 8;
  if (len != 6 + n * 12)
    return false;
  this->head_ = 0;
  this->count_ = 0;
  // Keep the newest if the ring got smaller.
  size_t skip = n > this->buf_.size() ? n - this->buf_.size() : 0;
  for (size_t k = skip; k < n; k++) {
    const uint8_t *b = data + 6 + k * 12;
    Sample s;
    s.minute = (uint32_t) b[0] | (uint32_t) b[1] << 8 | (uint32_t) b[2] << 16 | (uint32_t) b[3] << 24;
    s.room = b[4];
    s.mode = b[5];
    s.power = b[6];
    s.temp = (int16_t) (b[8] | b[9] << 8);
    s.set = (int16_t) (b[10] | b[11] << 8);
    this->add(s);
  }
  return true;
}

RoomAlert room_alert(bool configured, bool heard, uint32_t age_ms, bool has_temp, float temp_c, float cold_c,
                     uint32_t uptime_ms, uint32_t silent_ms) {
  RoomAlert a;
  if (!configured)
    return a;
  a.silent = heard ? age_ms > silent_ms : uptime_ms > silent_ms;
  a.cold = heard && !a.silent && has_temp && temp_c < cold_c;
  return a;
}

Stats room_stats(const std::vector<Sample> &samples, uint16_t interval_min, uint16_t watts) {
  Stats st;
  size_t n_power = 0, n_on = 0;
  for (const Sample &s : samples) {
    if (s.temp != NO_TEMP) {
      float c = s.temp / 10.0f;
      if (!st.has_temp) {
        st.min_c = st.max_c = c;
        st.has_temp = true;
      } else {
        st.min_c = c < st.min_c ? c : st.min_c;
        st.max_c = c > st.max_c ? c : st.max_c;
      }
    }
    if (s.power != 0xff) {
      n_power++;
      if (s.power > 0)
        n_on++;
      st.heat_hours += (s.power / 100.0f) * interval_min / 60.0f;
    }
  }
  st.heat_share = n_power > 0 ? (float) n_on / (float) n_power : 0;
  st.kwh = st.heat_hours * watts / 1000.0f;
  return st;
}

// ---------------------------------------------------------------------------
// Temperatures per room and mode

static int16_t clamp_half(int16_t v, int16_t lo, int16_t hi) {
  v = (int16_t) (((v + (v >= 0 ? 2 : -2)) / 5) * 5);  // nearest 0.5 °C
  return v < lo ? lo : v > hi ? hi : v;
}

void temps_default(RoomTemps &rt) {
  for (auto &r : rt.t) {
    r[SLOT_CONFORT] = 190;
    r[SLOT_ECO] = 160;
    r[SLOT_HORS_GEL] = 70;
  }
}

int mode_slot(uint8_t mode) {
  switch (mode) {
    case 0x00:
      return SLOT_CONFORT;
    case 0x03:
      return SLOT_ECO;
    case 0x01:
    case 0x02:
      return SLOT_HORS_GEL;
    default:
      return -1;
  }
}

static int16_t eco_max(int16_t confort) { return confort - 5 < 190 ? (int16_t) (confort - 5) : (int16_t) 190; }

int16_t set_mode_temp(RoomTemps &rt, size_t room, uint8_t mode, int16_t tenths, int16_t max_c10) {
  int slot = mode_slot(mode);
  if (room >= 12 || slot < 0)
    return 0;
  int16_t *r = rt.t[room];
  if (max_c10 < 55 || max_c10 > 300)
    max_c10 = 300;
  if (slot == SLOT_CONFORT) {
    r[SLOT_CONFORT] = clamp_half(tenths, 55, max_c10);
    int16_t hi = eco_max(r[SLOT_CONFORT]);
    r[SLOT_ECO] = clamp_half(r[SLOT_ECO], hi < 55 ? hi : 55, hi);
  } else if (slot == SLOT_ECO) {
    int16_t hi = eco_max(r[SLOT_CONFORT]);
    r[SLOT_ECO] = clamp_half(tenths, hi < 55 ? hi : 55, hi);
  } else {
    r[SLOT_HORS_GEL] = clamp_half(tenths, 50, 100);
  }
  return r[slot];
}

uint8_t power_step(int pct) {
  if (pct < 63)
    return 55;
  return pct < 85 ? 70 : 100;
}

int16_t set_max_temp(RoomTemps &rt, RoomOpts &o, size_t room, int16_t tenths) {
  o.max_c10 = clamp_half(tenths, 55, 300);
  if (room < 12 && rt.t[room][SLOT_CONFORT] > o.max_c10)
    set_mode_temp(rt, room, 0x00, o.max_c10, o.max_c10);
  return o.max_c10;
}

void LinkWatch::report(uint32_t now_ms, bool answer) {
  bool same = this->burst_ms_ != 0 && now_ms - this->burst_ms_ < 5000;
  this->burst_ms_ = now_ms;
  if (same || answer)
    return;
  if (this->last_ms_ != 0) {
    uint32_t gap = now_ms - this->last_ms_;
    if (gap < 100000) {
      if (this->short_gaps_ < 255)
        this->short_gaps_++;
    } else if (gap > 150000) {
      this->short_gaps_ = 0;
      this->lost_ = false;
    }
    if (this->short_gaps_ >= 2)
      this->lost_ = true;
  }
  this->last_ms_ = now_ms;
}

int16_t mode_temp(const RoomTemps &rt, size_t room, uint8_t mode) {
  int slot = mode_slot(mode);
  return room < 12 && slot >= 0 ? rt.t[room][slot] : 0;
}

}  // namespace tempco_probe
}  // namespace esphome
