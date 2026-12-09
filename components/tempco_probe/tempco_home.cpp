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

}  // namespace tempco_probe
}  // namespace esphome
