// Tests of the heating app's pure logic (tempco_probe/tempco_home.cpp), on a PC:
//   g++ -std=c++17 -Wall -Wextra -Werror -I components tests/test_home.cpp
//       components/tempco_probe/tempco_home.cpp -o build/test_home
//   build/test_home

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "tempco_probe/tempco_home.h"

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

int main() {
  // JSON
  CHECK(json_str("a\"b\\c\n") == "\"a\\\"b\\\\c\\u000a\"", "%s", json_str("a\"b\\c\n").c_str());
  CHECK(json_str("Épok °C") == "\"Épok °C\"", "utf-8 kept");
  CHECK(json_num1(20.44f) == "20.4" && json_num1(NAN) == "null", "num");

  // Frame ring
  FrameRing ring(3);
  bool lost = true;
  CHECK(ring.since(0, 10, lost).empty() && !lost, "empty ring");
  for (int i = 0; i < 5; i++)
    ring.push(std::vector<uint8_t>{0x03, (uint8_t) i, 0xaa, 0xbb}, 1000 + i, -60.4f, 12.34f);
  CHECK(ring.size() == 3 && ring.last_seq() == 5, "ring size %u last %u", (unsigned) ring.size(),
        (unsigned) ring.last_seq());
  auto all = ring.since(0, 10, lost);
  CHECK(all.size() == 3 && all[0]->seq == 3 && all[2]->seq == 5 && !lost, "since 0");
  CHECK(all[0]->rssi == -60 && all[0]->foff_10hz == 1234 && all[0]->len == 4 && all[0]->data[1] == 2, "stored");
  auto part = ring.since(1, 10, lost);
  CHECK(part.size() == 3 && lost, "lost frames 2 reported");
  part = ring.since(4, 10, lost);
  CHECK(part.size() == 1 && part[0]->seq == 5 && !lost, "since 4");
  CHECK(ring.since(0, 2, lost).size() == 2, "max");
  std::vector<uint8_t> big(100, 0x11);
  ring.push(big, 1, -50, 0);
  CHECK(ring.since(5, 10, lost)[0]->len == 64, "truncated to 64");

  // Names (UTF-8 kept whole)
  char nm[NAME_LEN];
  copy_name(nm, "Télécommande de la chambre parentale");
  CHECK(strlen(nm) <= NAME_LEN - 1 && std::string(nm).find("Télécommande") == 0, "%s", nm);
  copy_name(nm, "aaaaaaaaaaaaaaaaaaaaaaé");  // 22 a + é (2 bytes) = 24 bytes: é dropped whole
  CHECK(strlen(nm) == 22, "utf-8 not cut: %u", (unsigned) strlen(nm));
  NamesStore names;
  CHECK(set_name(names, 0xf11a6571, "Epok salon") && get_name(names, 0xf11a6571) == "Epok salon", "name set");
  CHECK(set_name(names, 0xf11a6571, "Epok séjour") && names.n == 1 && get_name(names, 0xf11a6571) == "Epok séjour",
        "name changed");
  CHECK(set_name(names, 0xf11a6571, "") && names.n == 0 && get_name(names, 0xf11a6571).empty(), "name removed");
  for (uint32_t i = 0; i < MAX_NAMES; i++)
    set_name(names, 0x1000 + i, "x");
  CHECK(!set_name(names, 0x9999, "y") && names.n == MAX_NAMES, "names full");

  // Rooms
  RoomsStore rooms;
  CHECK(set_room(rooms, -1, "Salon", 1500, 0xf11a6571, 0xf14f8b6c) && rooms.n == 1, "room added");
  CHECK(set_room(rooms, -1, "Cuisine", 1000, 0xf1000002, 0) && rooms.n == 2, "room 2");
  CHECK(set_room(rooms, 0, "Séjour", 1250, 0xf11a6571, 0xf14f8b6c) && rooms.rooms[0].watts == 1250 &&
            std::string(rooms.rooms[0].name) == "Séjour",
        "room edited");
  CHECK(!set_room(rooms, 5, "x", 1, 0, 0), "bad index");
  CHECK(remove_room(rooms, 0) && rooms.n == 1 && std::string(rooms.rooms[0].name) == "Cuisine", "room removed");

  // History
  History h(5);
  for (uint32_t m = 0; m < 4; m++) {
    h.add(Sample{m * 10, 0, 0, (uint8_t) (m % 2 ? 100 : 0), (int16_t) (190 + m), 200});
    h.add(Sample{m * 10, 1, 3, 0xff, NO_TEMP, 170});
  }
  CHECK(h.size() == 5, "history capped");
  auto r0 = h.query(0, 0);
  CHECK(r0.size() == 2 && r0[0].minute == 20 && r0[1].minute == 30, "room 0: %u", (unsigned) r0.size());
  CHECK(h.query(1, 25).size() == 1, "from minute");
  Stats st = room_stats(r0, 10, 1500);
  CHECK(st.has_temp && fabsf(st.min_c - 19.2f) < 0.01f && fabsf(st.max_c - 19.3f) < 0.01f, "min max %.2f %.2f",
        st.min_c, st.max_c);
  CHECK(fabsf(st.heat_hours - 10.0f / 60.0f) < 0.001f && fabsf(st.heat_share - 0.5f) < 0.001f, "heat %.3f %.2f",
        st.heat_hours, st.heat_share);
  CHECK(fabsf(st.kwh - 0.25f) < 0.001f, "kwh %.3f", st.kwh);
  Stats none = room_stats(h.query(1, 0), 10, 1000);
  CHECK(!none.has_temp && none.kwh == 0, "no data");
  h.drop_room(0);
  auto rest = h.query(-1, 0);
  CHECK(rest.size() == 3 && rest[0].room == 0 && rest[0].set == 170, "drop room shifts: %u", (unsigned) rest.size());

  // History in flash
  History h2(4);
  h2.add(Sample{29000000, 0, 3, 64, 205, -32000});
  h2.add(Sample{29000010, 1, 8, 0xff, NO_TEMP, 170});
  std::vector<uint8_t> blob = h2.serialize();
  CHECK(blob.size() == 6 + 2 * 12, "blob size %u", (unsigned) blob.size());
  History h3(4);
  CHECK(h3.load(blob.data(), blob.size()), "load");
  auto back = h3.query(-1, 0);
  CHECK(back.size() == 2 && back[0].minute == 29000000 && back[0].power == 64 && back[0].temp == 205 &&
            back[0].set == -32000 && back[1].temp == NO_TEMP && back[1].mode == 8,
        "round trip");
  History small(1);
  CHECK(small.load(blob.data(), blob.size()) && small.size() == 1 && small.query(-1, 0)[0].room == 1, "keeps newest");
  blob[2] = 9;
  CHECK(!h3.load(blob.data(), blob.size()), "bad version refused");
  CHECK(!h3.load(blob.data(), 5), "short refused");

  // Alerts
  const uint32_t M = 60000;
  RoomAlert a = room_alert(true, true, 5 * M, true, 4.5f, 5.0f, 100 * M, 30 * M);
  CHECK(!a.silent && a.cold, "cold");
  a = room_alert(true, true, 31 * M, true, 4.5f, 5.0f, 100 * M, 30 * M);
  CHECK(a.silent && !a.cold, "silent, stale temperature not cold");
  a = room_alert(true, false, 0, false, 0, 5.0f, 10 * M, 30 * M);
  CHECK(!a.silent && !a.cold, "never heard, just booted");
  a = room_alert(true, false, 0, false, 0, 5.0f, 31 * M, 30 * M);
  CHECK(a.silent, "never heard after 30 min");
  a = room_alert(false, false, 0, false, 0, 5.0f, 99 * M, 30 * M);
  CHECK(!a.silent && !a.cold, "no radiator configured");

  // Temperatures per mode (remote's rules).
  {
    RoomTemps rt;
    temps_default(rt);
    CHECK(mode_temp(rt, 0, 0) == 190 && mode_temp(rt, 0, 3) == 160 && mode_temp(rt, 0, 2) == 70 &&
              mode_temp(rt, 0, 1) == 70,
          "defaults");
    CHECK(set_mode_temp(rt, 0, 3, 195) == 185, "eco <= confort - 0.5");
    CHECK(set_mode_temp(rt, 0, 0, 250) == 250 && set_mode_temp(rt, 0, 3, 230) == 190, "eco <= 19");
    CHECK(set_mode_temp(rt, 0, 0, 170) == 170 && mode_temp(rt, 0, 3) == 165, "confort lowered: eco follows");
    CHECK(set_mode_temp(rt, 0, 2, 30) == 50 && set_mode_temp(rt, 0, 2, 120) == 100, "hors gel 5-10");
    CHECK(set_mode_temp(rt, 0, 0, 10) == 55 && set_mode_temp(rt, 0, 0, 400) == 300, "confort 5.5-30");
    CHECK(set_mode_temp(rt, 0, 0, 213) == 215 && set_mode_temp(rt, 0, 0, 212) == 210, "steps of 0.5");
    CHECK(set_mode_temp(rt, 0, 0, 55) == 55 && mode_temp(rt, 0, 3) == 50, "confort at minimum");
    CHECK(set_mode_temp(rt, 0, 8, 200) == 0 && set_mode_temp(rt, 12, 0, 200) == 0, "invalid");
  }

  // Maximum temperature and power limit (advanced settings of the remote).
  {
    RoomTemps rt;
    temps_default(rt);
    RoomOpts o;
    set_mode_temp(rt, 1, 0, 240);
    CHECK(set_max_temp(rt, o, 1, 220) == 220 && mode_temp(rt, 1, 0) == 220, "max caps confort");
    CHECK(set_mode_temp(rt, 1, 0, 250, o.max_c10) == 220, "confort above max refused");
    CHECK(set_max_temp(rt, o, 1, 175) == 175 && mode_temp(rt, 1, 3) == 160, "eco below max - 0.5 stays");
    CHECK(set_max_temp(rt, o, 1, 160) == 160 && mode_temp(rt, 1, 0) == 160 && mode_temp(rt, 1, 3) == 155,
          "eco follows max");
    CHECK(set_max_temp(rt, o, 1, 500) == 300 && set_max_temp(rt, o, 1, 0) == 55, "max 5.5-30");
    CHECK(power_step(55) == 55 && power_step(70) == 70 && power_step(100) == 100 && power_step(0) == 55 &&
              power_step(80) == 70 && power_step(90) == 100,
          "power steps");
  }

  // Lost link: reports every 3 min (three frames 1 s apart), then every minute.
  {
    LinkWatch w;
    uint32_t t = 10000;
    for (int k = 0; k < 5; k++, t += 180000)
      for (int f = 0; f < 3; f++)
        w.report(t + f * 1000, false);
    CHECK(!w.lost(), "3-min reports: link ok");
    w.report(t, true);  // answers to the module don't count
    w.report(t + 30000, true);
    CHECK(!w.lost(), "answers ignored");
    t += 60000;
    for (int k = 0; k < 3; k++, t += 60000)
      w.report(t, false);
    CHECK(w.lost(), "1-min reports: link lost");
    t += 120000;
    w.report(t, false);
    CHECK(!w.lost(), "back to 3 min: link ok");
  }

  printf("%d checks, %d failed\n", g_checks, g_failed);
  return g_failed == 0 ? 0 : 1;
}
