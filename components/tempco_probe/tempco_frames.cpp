#include "tempco_frames.h"

#include <algorithm>
#include <cstdio>

namespace esphome {
namespace tempco_probe {

uint16_t crc16(const std::vector<uint8_t> &d, size_t from, size_t to) {
  uint16_t c = 0xFFFF;
  for (size_t i = from; i < to; i++) {
    c ^= d[i];
    for (int b = 0; b < 8; b++)
      c = (c & 1) ? (c >> 1) ^ 0xA001 : c >> 1;
  }
  return c;
}

uint32_t get_u32(const std::vector<uint8_t> &p, size_t i) {
  return (uint32_t) p[i] << 24 | (uint32_t) p[i + 1] << 16 | (uint32_t) p[i + 2] << 8 | p[i + 3];
}

bool is_e3_layout(const std::vector<uint8_t> &p) { return p.size() >= 13 && p[5] == 0xc6; }

bool app_crc_ok(const std::vector<uint8_t> &p) {
  if (p.size() < 4)
    return false;
  uint16_t c = crc16(p, 1, p.size() - 2);
  return c == (p[p.size() - 2] | p[p.size() - 1] << 8);
}

bool is_broadcast(uint32_t id) {
  // f1 10 00 nn and d0 00 00 nn: pairing beacons; 00 ff ff ff: unpaired device.
  return (id & 0xffffff00) == 0xf1100000 || (id & 0xffffff00) == 0xd0000000 || id == 0x00ffffff;
}

std::string hex_bytes(const std::vector<uint8_t> &p) {
  std::string out;
  char buf[4];
  for (size_t i = 0; i < p.size(); i++) {
    snprintf(buf, sizeof(buf), i == 0 ? "%02x" : " %02x", p[i]);
    out += buf;
  }
  return out;
}

std::string id_text(uint32_t id) {
  char buf[12];
  snprintf(buf, sizeof(buf), "%08X", (unsigned) id);
  return buf;
}

bool parse_id(const std::string &s, uint32_t &out) {
  std::string t;
  for (char ch : s)
    if (ch != ' ')
      t += ch;
  if (t.size() != 8)
    return false;
  uint32_t v = 0;
  for (char ch : t) {
    int d;
    if (ch >= '0' && ch <= '9')
      d = ch - '0';
    else if (ch >= 'a' && ch <= 'f')
      d = ch - 'a' + 10;
    else if (ch >= 'A' && ch <= 'F')
      d = ch - 'A' + 10;
    else
      return false;
    v = v << 4 | (uint32_t) d;
  }
  out = v;
  return true;
}

float f10_to_c(int tenths_f) { return ((float) tenths_f / 10.0f - 32.0f) * 5.0f / 9.0f; }

std::string c_text(float c) {
  char buf[16];
  snprintf(buf, sizeof(buf), "%.1f", c);
  std::string s = buf;
  std::replace(s.begin(), s.end(), '.', ',');
  if (s == "-0,0")
    s = "0,0";
  return s;
}

const char *mode_name(uint8_t mode) {
  switch (mode) {
    case 0x00:
      return "confort";
    case 0x01:
      return "arrêt";
    case 0x02:
      return "hors gel";
    case 0x03:
      return "éco";
    case 0x04:
      return "minuterie";
    case 0x08:
      return "auto, période confort";
    case 0x0b:
      return "auto, période éco";
    case 0x10:
      return "manuel";
    default:
      return "mode inconnu";
  }
}

const char *cmd_name(uint8_t cmd) {
  switch (cmd) {
    case 0x19:
      return "demande de rapport";
    case 0xdf:
      return "rapport d'état";
    case 0x45:
      return "consigne envoyée";
    case 0x01:
      return "accusé de réception";
    case 0x00:
      return "demande d'appairage";
    case 0x8d:
      return "rapport d'état (thermostat)";
    default:
      return "commande inconnue";
  }
}

// Walks the tags from the command byte; calls f(tag, value_index, value_len).
template<typename F> static size_t walk_tags(const std::vector<uint8_t> &p, F f) {
  if (p.size() < 13)
    return 0;
  size_t i = 10, end = p.size() - 2;
  while (i < end && p[i] != 0x00) {
    size_t n = (size_t) (p[i] >> 6) + 1;
    if (i + 1 + n > end)
      break;
    f(p[i], i + 1, n);
    i += 1 + n;
  }
  return i;
}

std::string tags_text(const std::vector<uint8_t> &p) {
  std::string out;
  char buf[8];
  size_t i = walk_tags(p, [&](uint8_t tag, size_t at, size_t n) {
    snprintf(buf, sizeof(buf), "%s%02x=", out.empty() ? "" : " ", tag);
    out += buf;
    for (size_t k = 0; k < n; k++) {
      snprintf(buf, sizeof(buf), "%02x", p[at + k]);
      out += buf;
    }
  });
  if (p.size() >= 13 && i < p.size() - 2) {
    out += out.empty() ? "|" : " |";
    for (; i < p.size() - 2; i++) {
      snprintf(buf, sizeof(buf), " %02x", p[i]);
      out += buf;
    }
  }
  return out;
}

Decoded decode(const std::vector<uint8_t> &p) {
  Decoded d;
  d.e3 = is_e3_layout(p);
  d.crc_ok = app_crc_ok(p);
  if (!d.e3)
    return d;
  d.from = get_u32(p, 1);
  d.to = get_u32(p, 6);
  d.cmd = p[10];
  bool first = true;
  walk_tags(p, [&](uint8_t tag, size_t at, size_t n) {
    bool is_first = first;
    first = false;
    if (tag == 0x4b && n == 2) {
      d.has_room = true;
      d.room_c = f10_to_c(p[at] << 8 | p[at + 1]);
    } else if ((tag == 0x8a || tag == 0x94) && n == 3) {
      d.has_setpoint = true;
      d.setpoint_c = f10_to_c(p[at] << 8 | p[at + 1]);
      d.mode = p[at + 2];
    } else if (tag == 0xe1 && n == 4 && d.cmd == 0x8d && (d.from >> 24) == 0xd0) {
      d.has_limit = true;
      d.limit_pct = p[at + 1];
    } else if (tag == 0xbb && n == 3 && d.cmd == 0x8d && (d.from >> 24) == 0xd0) {
      d.has_window = true;
      d.window = (p[at] & 0x01) != 0;
    } else if (tag == 0xe1 && n == 4) {
      d.has_power = true;
      d.power_pct = p[at + 2];
    } else if (tag == 0xdf && is_first && n == 4) {
      d.changed_on_device = (p[at + 1] & 0x01) != 0;
      if ((d.from >> 24) == 0xd0) {
        d.has_heating = true;
        d.heating = (p[at + 2] & 0x01) != 0;
      }
    } else if (tag == 0xda && n == 4 && d.cmd == 0xdf) {
      d.has_heat_s = true;
      d.heat_s = (uint16_t) (p[at] << 8 | p[at + 1]);
    } else if (tag == 0xb2 && n == 3) {
      d.has_clock = true;
      d.hh = p[at];
      d.mm = p[at + 1];
      d.ss = p[at + 2];
    }
  });
  // A device's first report after power-up can carry a nonsense temperature.
  if (d.has_room && (d.room_c < -20.0f || d.room_c > 50.0f))
    d.has_room = false;
  return d;
}

std::string describe(const std::vector<uint8_t> &p) {
  Decoded d = decode(p);
  if (!d.e3)
    return "trame d'un autre format (" + std::to_string(p.size()) + " octets) : " + hex_bytes(p);
  std::string s = id_text(d.from) + " -> " + id_text(d.to);
  if (is_broadcast(d.to))
    s += " (diffusion)";
  s += " ";
  s += cmd_name(d.cmd);
  char buf[8];
  snprintf(buf, sizeof(buf), " [%02x]", d.cmd);
  s += buf;
  if (!d.crc_ok)
    s += " CRC FAUX";
  std::vector<std::string> parts;
  if (d.has_room)
    parts.push_back("pièce " + c_text(d.room_c) + " °C");
  if (d.has_setpoint)
    parts.push_back("consigne " + c_text(d.setpoint_c) + " °C (" + mode_name(d.mode) + ")");
  if (d.has_power)
    parts.push_back("puissance " + std::to_string(d.power_pct) + " %");
  if (d.has_limit)
    parts.push_back("limite de puissance " + std::to_string(d.limit_pct) + " %");
  if (d.has_window)
    parts.push_back(d.window ? "détection fenêtre active" : "détection fenêtre désactivée");
  if (d.changed_on_device)
    parts.push_back("modifié sur l'appareil");
  if (d.has_clock) {
    char clk[24];
    snprintf(clk, sizeof(clk), "horloge %02u:%02u:%02u", d.hh, d.mm, d.ss);
    parts.push_back(clk);
  }
  for (size_t i = 0; i < parts.size(); i++)
    s += (i == 0 ? " : " : ", ") + parts[i];
  return s;
}

std::vector<uint8_t> build_poll(uint32_t from, uint32_t to) {
  std::vector<uint8_t> e;
  for (int sh = 24; sh >= 0; sh -= 8)
    e.push_back((uint8_t) (from >> sh));
  e.push_back(0xc6);
  for (int sh = 24; sh >= 0; sh -= 8)
    e.push_back((uint8_t) (to >> sh));
  e.push_back(0x19);
  e.push_back(0x00);
  uint16_t c = crc16(e, 0, e.size());
  e.push_back(c & 0xff);
  e.push_back(c >> 8);
  return e;
}

static void put_u32(std::vector<uint8_t> &e, uint32_t v) {
  for (int sh = 24; sh >= 0; sh -= 8)
    e.push_back((uint8_t) (v >> sh));
}

static void add_crc(std::vector<uint8_t> &e) {
  uint16_t c = crc16(e, 0, e.size());
  e.push_back(c & 0xff);
  e.push_back(c >> 8);
}

std::vector<uint8_t> build_beacon(uint32_t ctrl, uint8_t n) {
  std::vector<uint8_t> e;
  if (n & 1) {
    put_u32(e, ctrl);
    e.insert(e.end(), {0xc6, 0xf1, 0x10, 0x00, n});
  } else {
    put_u32(e, 0xd0000000 | (ctrl & 0x00ffffff));
    e.insert(e.end(), {0xc6, 0xd0, 0x00, 0x00, n});
  }
  e.insert(e.end(), {0x00, 0x00, 0x03, 0x04});
  add_crc(e);
  return e;
}

std::vector<uint8_t> build_call(uint32_t from) {
  std::vector<uint8_t> e;
  put_u32(e, from);
  e.push_back(0xc6);
  put_u32(e, 0xd0000000);
  e.insert(e.end(), {0x00, 0x00});
  add_crc(e);
  return e;
}

std::vector<uint8_t> build_accept(uint32_t ctrl, uint32_t radiator) {
  std::vector<uint8_t> e;
  put_u32(e, ctrl);
  e.push_back(0xc6);
  put_u32(e, radiator);
  e.insert(e.end(), {0x01, 0x00});
  add_crc(e);
  return e;
}

uint16_t c_to_f10(float c) { return (uint16_t) ((c * 9.0f / 5.0f + 32.0f) * 10.0f + 0.5f); }

bool build_command(const std::vector<uint8_t> &tmpl, uint32_t from, uint32_t to, uint16_t f10, uint8_t mode,
                   std::vector<uint8_t> &out) {
  if (!is_e3_layout(tmpl) || !app_crc_ok(tmpl))
    return false;
  std::vector<uint8_t> c = tmpl;
  for (int k = 0; k < 4; k++) {
    c[1 + k] = (uint8_t) (from >> (24 - 8 * k));
    c[6 + k] = (uint8_t) (to >> (24 - 8 * k));
  }
  bool found = false;
  walk_tags(c, [&](uint8_t tag, size_t at, size_t n) {
    if ((tag == 0x8a || tag == 0x94) && n == 3 && !found) {
      c[at] = (uint8_t) (f10 >> 8);
      c[at + 1] = (uint8_t) (f10 & 0xff);
      c[at + 2] = mode;
      found = true;
    }
  });
  if (!found)
    return false;
  out.assign(c.begin() + 1, c.end() - 2);
  add_crc(out);
  return true;
}

std::vector<uint8_t> build_report(uint32_t from, uint32_t to, uint16_t room_f10, uint16_t set_f10, uint8_t mode,
                                  bool ask) {
  std::vector<uint8_t> e;
  put_u32(e, from);
  e.push_back(0xc6);
  put_u32(e, to);
  e.insert(e.end(), {0x8d, 0x00, (uint8_t) (ask ? 0x01 : 0x00), (uint8_t) ((mode & 0x08) ? 0x04 : 0x00)});
  e.insert(e.end(), {0x4b, (uint8_t) (room_f10 >> 8), (uint8_t) (room_f10 & 0xff)});
  e.insert(e.end(), {0x8a, (uint8_t) (set_f10 >> 8), (uint8_t) (set_f10 & 0xff), mode});
  e.insert(e.end(), {0x8e, 0x0a, 0x24, 0x17});
  add_crc(e);
  return e;
}

std::vector<uint8_t> build_report_full(uint32_t from, uint32_t to, uint16_t room_f10, uint16_t set_f10, uint8_t mode,
                                       bool ask, uint8_t power_pct, bool window, uint8_t kind) {
  return build_report_opts(from, to, room_f10, set_f10, mode, ask, power_pct, window ? 1 : 0, -1, kind);
}

std::vector<uint8_t> build_report_opts(uint32_t from, uint32_t to, uint16_t room_f10, uint16_t set_f10, uint8_t mode,
                                       bool ask, int power_pct, int window, int boost_min, uint8_t kind) {
  std::vector<uint8_t> e;
  put_u32(e, from);
  e.push_back(0xc6);
  put_u32(e, to);
  e.insert(e.end(), {0x8d, 0x00, (uint8_t) (ask ? 0x01 : 0x00), 0x04});
  e.insert(e.end(), {0x8a, (uint8_t) (set_f10 >> 8), (uint8_t) (set_f10 & 0xff), mode});
  e.insert(e.end(), {0x4b, (uint8_t) (room_f10 >> 8), (uint8_t) (room_f10 & 0xff)});
  e.insert(e.end(), {0x3b, 0x00, 0x8e, 0x0a, 0x24, kind, 0x45, 0x00, 0x00});
  if (power_pct >= 0)
    e.insert(e.end(), {0xe1, 0x00, (uint8_t) power_pct, 0x00, 0x00});
  if (boost_min >= 0)
    e.insert(e.end(), {0x5b, (uint8_t) (boost_min >> 8), (uint8_t) (boost_min & 0xff)});
  e.insert(e.end(), {0x0e, 0x00});
  if (window >= 0)
    e.insert(e.end(), {0xbb, (uint8_t) (window ? 0x81 : 0x80), 0x00, 0x00});
  add_crc(e);
  return e;
}

uint32_t controller_id_from_mac(uint8_t mac4, uint8_t mac5) { return 0xf14f0000 | (uint32_t) mac4 << 8 | mac5; }

// ---------------------------------------------------------------------------
// Registry

void Registry::add(const std::vector<uint8_t> &p, float rssi, float foff_khz, uint32_t now_ms) {
  if (!is_e3_layout(p) || !app_crc_ok(p)) {
    this->other_++;
    this->last_other_ = hex_bytes(p);
    return;
  }
  this->valid_++;
  Decoded d = decode(p);
  if (this->devs_.find(d.from) == this->devs_.end() && this->devs_.size() >= 24) {
    // Forget the device heard least recently.
    auto oldest = this->devs_.begin();
    for (auto it = this->devs_.begin(); it != this->devs_.end(); ++it)
      if (it->second.last_ms < oldest->second.last_ms)
        oldest = it;
    this->devs_.erase(oldest);
  }
  Dev &v = this->devs_[d.from];
  v.count++;
  v.last_ms = now_ms;
  v.last_to = d.to;
  v.rssi = rssi;
  v.foff_sum += foff_khz;
  v.foff_n++;
  bool seen = false;
  for (uint8_t i = 0; i < v.n_cmds; i++)
    seen |= v.cmds[i] == d.cmd;
  if (!seen && v.n_cmds < sizeof(v.cmds))
    v.cmds[v.n_cmds++] = d.cmd;
  if (d.has_room) {
    v.has_room = true;
    v.room_c = d.room_c;
  }
  if (d.has_setpoint) {
    v.has_setpoint = true;
    v.setpoint_c = d.setpoint_c;
    v.mode = d.mode;
    v.state_ms = now_ms;
  }
  if (d.has_power) {
    v.has_power = true;
    v.power = d.power_pct;
  }
  if (d.has_heating) {
    v.has_heating = true;
    v.heating = d.heating;
  }
  if (d.has_heat_s) {
    uint32_t dt = now_ms - v.heat_ms;
    if (v.has_heat && dt >= 20000) {
      uint16_t ds = (uint16_t) (d.heat_s - v.heat_s);
      float pct = (float) ds * 100000.0f / (float) dt;
      v.has_power = true;
      v.power = (uint8_t) (pct > 100.0f ? 100 : pct + 0.5f);
      v.heat_s = d.heat_s;
      v.heat_ms = now_ms;
    } else if (!v.has_heat) {
      v.has_heat = true;
      v.heat_s = d.heat_s;
      v.heat_ms = now_ms;
    }
  }
  uint64_t key = (uint64_t) d.from << 32 | d.to;
  if (this->links_.find(key) == this->links_.end() && this->links_.size() >= 48) {
    auto oldest = this->links_.begin();
    for (auto it = this->links_.begin(); it != this->links_.end(); ++it)
      if (it->second.last_ms < oldest->second.last_ms)
        oldest = it;
    this->links_.erase(oldest);
  }
  Link &l = this->links_[key];
  l.count++;
  l.last_ms = now_ms;
  l.last = p;
}

static std::string ago(uint32_t now_ms, uint32_t ms) {
  uint32_t s = (now_ms - ms) / 1000;
  if (s < 120)
    return std::to_string(s) + " s";
  if (s < 7200)
    return std::to_string(s / 60) + " min";
  return std::to_string(s / 3600) + " h";
}

std::string Registry::summary(uint32_t now_ms, size_t max_len) const {
  (void) now_ms;
  if (this->devs_.empty() && this->other_ == 0)
    return "rien entendu pour l'instant";
  std::vector<std::pair<uint32_t, const Dev *>> list;
  for (auto &kv : this->devs_)
    list.emplace_back(kv.first, &kv.second);
  std::sort(list.begin(), list.end(),
            [](const std::pair<uint32_t, const Dev *> &a, const std::pair<uint32_t, const Dev *> &b) {
              return a.second->last_ms > b.second->last_ms;
            });
  std::string out;
  char buf[24];
  for (auto &e : list) {
    const Dev &v = *e.second;
    std::string item = id_text(e.first) + ">" + id_text(v.last_to) + " x" + std::to_string(v.count);
    snprintf(buf, sizeof(buf), " %.0fdBm", v.rssi);
    item += buf;
    if (v.has_room)
      item += " " + c_text(v.room_c) + "°C";
    std::string sep = out.empty() ? "" : "; ";
    if (out.size() + sep.size() + item.size() > max_len - 12) {
      out += "; ...";
      break;
    }
    out += sep + item;
  }
  if (this->other_ > 0) {
    std::string tail = (out.empty() ? "" : "; ") + std::to_string(this->other_) + " autres";
    if (out.size() + tail.size() <= max_len)
      out += tail;
  }
  return out;
}

std::vector<std::string> Registry::details(uint32_t now_ms) const {
  std::vector<std::string> out;
  char buf[48];
  for (auto &kv : this->devs_) {
    const Dev &v = kv.second;
    std::string s = "appareil " + id_text(kv.first) + " : " + std::to_string(v.count) + " trames, vers " +
                    id_text(v.last_to) + ", commandes";
    for (uint8_t i = 0; i < v.n_cmds; i++) {
      snprintf(buf, sizeof(buf), " %02x", v.cmds[i]);
      s += buf;
    }
    snprintf(buf, sizeof(buf), ", signal %.0f dBm, écart %.1f kHz", v.rssi,
             v.foff_n > 0 ? v.foff_sum / (float) v.foff_n : 0.0f);
    s += buf;
    if (v.has_room)
      s += ", pièce " + c_text(v.room_c) + " °C";
    if (v.has_setpoint)
      s += ", consigne " + c_text(v.setpoint_c) + " °C (" + mode_name(v.mode) + ")";
    s += ", il y a " + ago(now_ms, v.last_ms);
    out.push_back(s);
  }
  for (auto &kv : this->links_) {
    uint32_t from = (uint32_t) (kv.first >> 32), to = (uint32_t) kv.first;
    out.push_back("échange " + id_text(from) + " -> " + id_text(to) + " : " + std::to_string(kv.second.count) +
                  " trames, dernière il y a " + ago(now_ms, kv.second.last_ms) + " : " + hex_bytes(kv.second.last));
  }
  if (this->other_ > 0)
    out.push_back(std::to_string(this->other_) + " trames d'un autre format, dernière : " + this->last_other_);
  return out;
}

const std::vector<uint8_t> *Registry::last_frame(uint32_t from, uint32_t to) const {
  auto it = this->links_.find((uint64_t) from << 32 | to);
  return it == this->links_.end() ? nullptr : &it->second.last;
}

uint32_t Registry::last_heard(uint32_t id) const {
  auto it = this->devs_.find(id);
  return it == this->devs_.end() ? 0 : it->second.last_ms;
}

bool Registry::latest_link(uint32_t &from, uint32_t &to) const {
  bool found = false;
  uint32_t best = 0;
  for (auto &kv : this->links_) {
    uint32_t t = (uint32_t) kv.first;
    if (is_broadcast(t))
      continue;
    if (!found || kv.second.last_ms >= best) {
      found = true;
      best = kv.second.last_ms;
      from = (uint32_t) (kv.first >> 32);
      to = t;
    }
  }
  return found;
}

}  // namespace tempco_probe
}  // namespace esphome
