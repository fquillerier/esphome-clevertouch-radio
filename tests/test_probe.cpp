// Tests of the listening tool's pure logic (tempco_probe/tempco_frames.cpp), on
// a PC, with the frames of docs/PROTOCOL.md:
//   g++ -std=c++17 -Wall -Wextra -Werror -I components tests/test_probe.cpp
//       components/tempco_probe/tempco_frames.cpp -o build/test_probe
//   build/test_probe

#include <cstdio>
#include <string>
#include <vector>

#include "tempco_probe/tempco_frames.h"

using namespace esphome::tempco_probe;

static int g_failed = 0, g_checks = 0;

#define CHECK(cond, ...) \
  do { \
    g_checks++; \
    if (!(cond)) { \
      g_failed++; \
      printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
      printf(__VA_ARGS__); \
      printf("\n"); \
    } \
  } while (0)

static std::vector<uint8_t> hex(const std::string &s) {
  std::vector<uint8_t> out;
  std::string t;
  for (char ch : s)
    if (ch != ' ' && ch != '|')
      t += ch;
  for (size_t i = 0; i + 1 < t.size(); i += 2)
    out.push_back((uint8_t) std::stoi(t.substr(i, 2), nullptr, 16));
  return out;
}

// Length byte + payload + CRC, from a payload written without them.
static std::vector<uint8_t> frame(const std::string &payload) {
  std::vector<uint8_t> e = hex(payload);
  uint16_t c = crc16(e, 0, e.size());
  e.push_back(c & 0xff);
  e.push_back(c >> 8);
  e.insert(e.begin(), (uint8_t) e.size());
  return e;
}

static bool contains(const std::string &s, const std::string &part) { return s.find(part) != std::string::npos; }

int main() {
  // The poll example of PROTOCOL.md, CRC 88 dc.
  std::vector<uint8_t> poll = hex("0d f14f8b6c c6 f11a6571 19 00 88 dc");
  CHECK(app_crc_ok(poll), "poll CRC");
  CHECK(is_e3_layout(poll), "poll layout");
  std::vector<uint8_t> built = build_poll(0xf14f8b6c, 0xf11a6571);
  CHECK(std::vector<uint8_t>(poll.begin() + 1, poll.end()) == built, "build_poll: %s", hex_bytes(built).c_str());
  std::string d = describe(poll);
  CHECK(contains(d, "F14F8B6C -> F11A6571 demande de rapport [19]"), "%s", d.c_str());

  // Pairing frames (PROTOCOL.md: the length byte, 0f and 0d, counts the rest).
  std::vector<uint8_t> b1 = build_beacon(0xf14f8b6c, 1), b2 = build_beacon(0xf14f8b6c, 2);
  CHECK(b1.size() == 0x0f && b2.size() == 0x0f, "beacon sizes %u %u", (unsigned) b1.size(), (unsigned) b2.size());
  CHECK(hex_bytes(std::vector<uint8_t>(b1.begin(), b1.end() - 2)) == "f1 4f 8b 6c c6 f1 10 00 01 00 00 03 04",
        "beacon odd %s", hex_bytes(b1).c_str());
  CHECK(hex_bytes(std::vector<uint8_t>(b2.begin(), b2.end() - 2)) == "d0 4f 8b 6c c6 d0 00 00 02 00 00 03 04",
        "beacon even %s", hex_bytes(b2).c_str());
  std::vector<uint8_t> b1f = b1;
  b1f.insert(b1f.begin(), (uint8_t) b1.size());
  CHECK(app_crc_ok(b1f) && is_e3_layout(b1f) && is_broadcast(get_u32(b1f, 6)), "beacon CRC and broadcast");
  std::vector<uint8_t> acc = build_accept(0xf14f8b6c, 0xf11a6571);
  CHECK(acc.size() == 0x0d &&
            hex_bytes(std::vector<uint8_t>(acc.begin(), acc.end() - 2)) == "f1 4f 8b 6c c6 f1 1a 65 71 01 00",
        "accept %s", hex_bytes(acc).c_str());
  CHECK(controller_id_from_mac(0x8b, 0x6c) == 0xf14f8b6c, "controller id");

  // A radiator report: room 20.4 C, setpoint 14.5 C reduced.
  std::vector<uint8_t> df =
      frame("f11a6571 c6 f14f8b6c df 20 30 00 40 4b 02 b0 8a 02 45 03 e1 00 64 00 00 da 00 00 00 00 0a 47");
  CHECK(df[0] == 0x23, "df length byte %02x (PROTOCOL.md: 23)", df[0]);
  Decoded dd = decode(df);
  CHECK(dd.crc_ok && dd.e3 && dd.cmd == 0xdf, "df decode");
  CHECK(dd.has_room && c_text(dd.room_c) == "20,4", "room %s", c_text(dd.room_c).c_str());
  CHECK(dd.has_setpoint && c_text(dd.setpoint_c) == "14,5" && dd.mode == 3, "setpoint %s mode %u",
        c_text(dd.setpoint_c).c_str(), dd.mode);
  CHECK(!dd.changed_on_device, "not changed");
  d = describe(df);
  CHECK(contains(d, "rapport d'état [df] : pièce 20,4 °C, consigne 14,5 °C (éco), puissance 0 %"), "%s", d.c_str());

  // Changed on the radiator: timer 17.0 C.
  std::vector<uint8_t> tm =
      frame("f11a6571 c6 f14f8b6c df 20 31 00 40 4b 02 93 8a 02 72 04 5b 00 3c e1 00 64 00 00 da 00 00 00 00 0a 47");
  dd = decode(tm);
  CHECK(dd.changed_on_device && dd.mode == 4 && c_text(dd.setpoint_c) == "17,0", "timer %s", describe(tm).c_str());

  // Controller answer with its clock.
  std::vector<uint8_t> ans =
      frame("f14f8b6c c6 f11a6571 45 00 00 4b 02 b0 3b 00 4c 00 00 8e 00 00 84 cc 00 00 00 00 97 20 30 04 94 02 46 03 "
            "e1 00 64 00 00 da 00 00 00 00 5b 00 78 b2 0f 2d 13");
  CHECK(ans[0] == 0x38, "45 length byte %02x (PROTOCOL.md: 38)", ans[0]);
  d = describe(ans);
  CHECK(contains(d, "consigne envoyée [45]") && contains(d, "horloge 15:45:19"), "%s", d.c_str());

  // Off: 0.0 C, not "-0,0".
  dd = decode(frame("f14f8b6c c6 f11a6571 45 00 00 94 01 40 01"));
  CHECK(c_text(dd.setpoint_c) == "0,0" && dd.mode == 1, "off %s", c_text(dd.setpoint_c).c_str());

  // Bad CRC and foreign frames.
  std::vector<uint8_t> bad = df;
  bad[12] ^= 1;
  CHECK(!app_crc_ok(bad), "bad CRC detected");
  CHECK(contains(describe(bad), "CRC FAUX"), "%s", describe(bad).c_str());
  CHECK(!is_e3_layout(hex("05 01 02 03 04")), "short");
  CHECK(contains(describe(hex("05 01 02 03 04")), "autre format"), "foreign");

  // IDs.
  uint32_t id = 0;
  CHECK(parse_id("f14f8b6c", id) && id == 0xf14f8b6c, "parse lower");
  CHECK(parse_id("F1 4F 8B 6C", id) && id == 0xf14f8b6c, "parse spaced");
  CHECK(!parse_id("F14F8B6", id) && !parse_id("G14F8B6C", id), "parse invalid");
  CHECK(is_broadcast(0xf1100007) && is_broadcast(0xd0000008) && is_broadcast(0x00ffffff), "broadcasts");
  CHECK(!is_broadcast(0xf11a6571), "not broadcast");

  // Registry.
  Registry r;
  CHECK(r.summary(0) == "rien entendu pour l'instant", "empty: %s", r.summary(0).c_str());
  r.add(poll, -60, 12.0f, 1000);
  r.add(df, -55, 30.0f, 1200);
  r.add(hex("05 01 02 03 04"), -90, 0, 1300);
  r.add(frame("f14f8b6c c6 f1100003 00 00 03 04"), -60, 12.0f, 1400);  // beacon, broadcast
  CHECK(r.valid_frames() == 3 && r.other_frames() == 1, "counts %u %u", r.valid_frames(), r.other_frames());
  uint32_t from = 0, to = 0;
  CHECK(r.latest_link(from, to) && from == 0xf11a6571 && to == 0xf14f8b6c, "latest link %08X %08X", (unsigned) from,
        (unsigned) to);
  const std::vector<uint8_t> *last = r.last_frame(0xf14f8b6c, 0xf11a6571);
  CHECK(last != nullptr && *last == poll, "last frame");
  CHECK(r.last_heard(0xf11a6571) == 1200 && r.last_heard(0x12345678) == 0, "last heard");
  std::string s = r.summary(5000);
  CHECK(contains(s, "F11A6571>F14F8B6C x1 -55dBm 20,4°C") && contains(s, "1 autres"), "%s", s.c_str());
  CHECK(r.summary(5000, 40).size() <= 40, "summary length %u", (unsigned) r.summary(5000, 40).size());
  auto lines = r.details(5000);
  CHECK(lines.size() == 2 + 3 + 1, "details %u", (unsigned) lines.size());
  for (int i = 0; i < 40; i++)
    r.add(frame("f1" + std::string(i < 16 ? "0" : "") +
                [&] {
                  char b[8];
                  snprintf(b, sizeof(b), "%x", i);
                  return std::string(b);
                }() +
                "0000 c6 f14f8b6c 01 00 0a 47"),
          -70, 0, 2000 + i);
  CHECK(r.summary(9000).size() <= 255, "summary capped %u", (unsigned) r.summary(9000).size());

  // Real Deco/Delta remote frames (13/12/2026): hors gel 7 °C rebuilt as confort
  // 19 °C must give, byte for byte, the frame the remote sent for that setting.
  {
    std::vector<uint8_t> hg = hex("2a d03a135e c6 d0e00635 8d 00 01 04 8a 01 be 02 4b 02 f8 3b 00 8e 0a 24 5f 45 00 "
                                  "00 e1 00 64 00 00 0e 00 bb 81 00 00 df c7");
    std::vector<uint8_t> cf = hex("2a d03a135e c6 d0e00635 8d 00 01 04 8a 02 96 00 4b 02 f8 3b 00 8e 0a 24 5f 45 00 "
                                  "00 e1 00 64 00 00 0e 00 bb 81 00 00 6c cd");
    CHECK(app_crc_ok(hg) && app_crc_ok(cf), "remote frames CRC");
    CHECK(c_to_f10(19.0f) == 0x296 && c_to_f10(7.0f) == 0x1be && c_to_f10(15.5f) == 0x257, "c_to_f10");
    std::vector<uint8_t> out;
    CHECK(build_command(hg, 0xd03a135e, 0xd0e00635, c_to_f10(19.0f), 0x00, out), "build_command ok");
    CHECK(out == std::vector<uint8_t>(cf.begin() + 1, cf.end()), "build_command: %s", hex_bytes(out).c_str());
    CHECK(build_command(hg, 0xd04fb7d8, 0xd0e00635, c_to_f10(15.5f), 0x03, out) && out[0] == 0xd0 && out[3] == 0xd8,
          "build_command new ids");
    std::vector<uint8_t> beacon = build_beacon(0xf14fb7d8, 2);
    beacon.insert(beacon.begin(), (uint8_t) beacon.size());
    CHECK(!build_command(beacon, 1, 2, 0x296, 0, out), "build_command needs a setpoint tag");
  }

  // Report built from scratch = the bidirectional remote's frames (13/12/2026).
  {
    std::vector<uint8_t> r1 = hex("1a d03a4ce9 c6 d0e00635 8d 00 01 00 4b 02 c7 8a 03 14 00 8e 0a 24 17 ce 63");
    std::vector<uint8_t> b1 = build_report(0xd03a4ce9, 0xd0e00635, 0x2c7, 0x314, 0x00);
    CHECK(b1 == std::vector<uint8_t>(r1.begin() + 1, r1.end()), "build_report: %s", hex_bytes(b1).c_str());
    std::vector<uint8_t> r2 = hex("1a d03a4ce9 c6 d0e00635 8d 00 01 04 4b 02 cb 8a 03 5c 08 8e 0a 24 17 84 e5");
    std::vector<uint8_t> b2 = build_report(0xd03a4ce9, 0xd0e00635, 0x2cb, 0x35c, 0x08);
    CHECK(b2 == std::vector<uint8_t>(r2.begin() + 1, r2.end()), "build_report auto: %s", hex_bytes(b2).c_str());
    // Periodic report of the remote (keeps the receiver's link alive).
    std::vector<uint8_t> r3 = hex("1a d03a4ce9 c6 d0e00635 8d 00 00 00 4b 02 b0 8a 03 0b 00 8e 0a 24 17 8d 7f");
    std::vector<uint8_t> b3 = build_report(0xd03a4ce9, 0xd0e00635, 0x2b0, 0x30b, 0x00, false);
    CHECK(b3 == std::vector<uint8_t>(r3.begin() + 1, r3.end()), "build_report periodic: %s", hex_bytes(b3).c_str());
    // Receiver reports: the first one after power-up says 60 °C (ignored); the
    // heating counter (da) gives the power.
    std::vector<uint8_t> first =
        hex("22 d0e00635 c6 d03a4ce9 df 00 10 45 40 8a 03 5c 08 4b 05 78 1a 00 da 05 e4 00 00 0b "
            "01 0a 0b 55 60");
    Decoded df1 = decode(first);
    CHECK(df1.crc_ok && !df1.has_room && df1.has_heat_s && df1.heat_s == 0x05e4, "df first report");
    Registry g;
    g.add(hex("22 d0e00635 c6 d03a4ce9 df 00 10 05 40 8a 03 5c 08 4b 02 b1 1a 00 da 06 7e 00 00 0b 01 0a 0b 35 a9"),
          -55, 0, 1000);
    g.add(hex("22 d0e00635 c6 d03a4ce9 df 00 10 05 40 8a 03 5c 08 4b 02 b3 1a 00 da 06 95 00 00 0b 01 0a 0b 97 60"),
          -55, 0, 24000);
    const auto &dv = g.devices().at(0xd0e00635);
    CHECK(dv.has_room && dv.has_power && dv.power == 100, "heat power %u", (unsigned) dv.power);
    CHECK(dv.has_heating && dv.heating, "heating bit");
    Decoded idle = decode(
        hex("22 d0e00635 c6 d04fb7d8 df 00 20 04 40 8a 02 a8 00 4b 02 b1 1a 00 da 09 9d 00 00 0b 01 0a 0b 1d 00"));
    CHECK(idle.crc_ok && idle.has_heating && !idle.heating && idle.heat_s == 0x099d && idle.has_room, "df idle");
  }

  // Remote with advanced settings (14/12/2026): window detection off then on,
  // power limit 70 % then 100 %; the module's frame must be the same, byte for byte.
  {
    std::vector<uint8_t> off = hex("2a d03a135e c6 d0e00635 8d 00 01 04 8a 02 96 00 4b 03 41 3b 00 8e 0a 24 5f 45 00 "
                                   "00 e1 00 64 00 00 0e 00 bb 80 00 00 de 63");
    std::vector<uint8_t> on = hex("2a d03a135e c6 d0e00635 8d 00 01 04 8a 02 96 00 4b 03 43 3b 00 8e 0a 24 5f 45 00 "
                                  "00 e1 00 64 00 00 0e 00 bb 81 00 00 ac 41");
    std::vector<uint8_t> p70 = hex("2a d03a135e c6 d0e00635 8d 00 01 04 8a 02 96 00 4b 03 30 3b 00 8e 0a 24 5f 45 00 "
                                   "00 e1 00 46 00 00 0e 00 bb 80 00 00 35 24");
    std::vector<uint8_t> p55 = hex("2a d03a135e c6 d0e00635 8d 00 01 04 8a 02 96 00 4b 03 2b 3b 00 8e 0a 24 5f 45 00 "
                                   "00 e1 00 37 00 00 0e 00 bb 80 00 00 f5 9c");
    auto body = [](const std::vector<uint8_t> &f) { return std::vector<uint8_t>(f.begin() + 1, f.end()); };
    CHECK(build_report_full(0xd03a135e, 0xd0e00635, 0x341, 0x296, 0, true, 100, false, 0x5f) == body(off),
          "full report, window off");
    CHECK(build_report_full(0xd03a135e, 0xd0e00635, 0x343, 0x296, 0, true, 100, true, 0x5f) == body(on),
          "full report, window on");
    CHECK(build_report_full(0xd03a135e, 0xd0e00635, 0x330, 0x296, 0, true, 70, false, 0x5f) == body(p70),
          "full report 70 %%");
    CHECK(build_report_full(0xd03a135e, 0xd0e00635, 0x32b, 0x296, 0, true, 55, false, 0x5f) == body(p55),
          "full report 55 %%");
    std::vector<uint8_t> mine = build_report_full(0xd04fb7d8, 0xd0e00635, 0x341, 0x296, 0, true, 100, false);
    CHECK(mine[25] == 0x17 && mine[23] == 0x0a, "module: bidirectional remote kind (8e .. 17)");
    Decoded a = decode(on), b = decode(p70);
    CHECK(a.has_window && a.window && a.has_limit && a.limit_pct == 100 && !a.has_power, "decode window on");
    CHECK(b.has_window && !b.window && b.limit_pct == 70, "decode limit 70");
    CHECK(describe(p70).find("limite de puissance 70 %") != std::string::npos, "%s", describe(p70).c_str());
  }

  // Boost of the remote with advanced settings (14/12/2026): mode 04, 30 °C,
  // timer 29 min in tag 5b.
  {
    std::vector<uint8_t> b = hex("2d d03a135e c6 d0e00635 8d 00 01 04 8a 03 5c 04 4b 02 d4 3b 00 8e 0a 24 5f 45 00 00 "
                                 "e1 00 64 00 00 5b 00 1d 0e 00 bb 81 00 00 1b 38");
    CHECK(app_crc_ok(b), "boost frame CRC");
    CHECK(build_report_opts(0xd03a135e, 0xd0e00635, 0x2d4, 0x35c, 4, true, 100, 1, 29, 0x5f) ==
              std::vector<uint8_t>(b.begin() + 1, b.end()),
          "boost frame");
    std::vector<uint8_t> bare = build_report_opts(0xd04fb7d8, 0xd0e00635, 0x2d4, 0x35c, 4, true, -1, -1, 30);
    CHECK(bare.size() == 36 && bare[29] == 0x5b && bare[31] == 30, "boost without power/window tags");
  }

  // Pairing by the bidirectional remote (14/12/2026): its call and its accept.
  {
    std::vector<uint8_t> call = hex("0d d03a4ce9 c6 d0000000 00 00 91 85");
    std::vector<uint8_t> acc = hex("0d d03a4ce9 c6 d0e00635 01 00 01 45");
    CHECK(build_call(0xd03a4ce9) == std::vector<uint8_t>(call.begin() + 1, call.end()), "remote pairing call");
    CHECK(build_accept(0xd03a4ce9, 0xd0e00635) == std::vector<uint8_t>(acc.begin() + 1, acc.end()),
          "remote pairing accept");
  }

  printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed == 0 ? 0 : 1;
}
