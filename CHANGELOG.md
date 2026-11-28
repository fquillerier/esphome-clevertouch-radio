# Changelog

## 1.0.1 (2026-11-28)

- Pairing on a fresh install: the controller ID made from the MAC address is
  now `F14F` + the MAC's last two bytes, in the E3's range. Radiators ignored
  the beacon from 1.0.0's `F1` + three MAC bytes, so pairing without an E3 to
  learn from never worked. A 1.0.0 ID stored by a pairing attempt is dropped.
- Pairing on a fresh install: the frequency is now calibrated from any
  radiator heard, not only from ones already paired to this ESP, so the
  pairing beacon goes out on the radiators' frequency instead of at the
  module's own offset (46 kHz in the test).
  While pairing, the first calibration needs only one packet: the frame a
  radiator sends on entering pairing mode, in a house where nothing else
  transmits.
- Pairing on a fresh install after 10 quiet minutes: the frequency scan
  (after 10 min without a valid packet) no longer runs while no radiator has a
  radio ID, nor while pairing. Without an E3, silence is normal before the
  first pairing, and the scan had tuned the ESP away from the radiator by the
  time it was put into pairing mode. Pairing during a scan returns to the
  stored correction first.
- The frequency correction is now added to the `frequency:` of the `cc1101:`
  block instead of a fixed 868.35 MHz, so a module too far off to hear any
  radiator before its first calibration can be helped by trying other values
  (README: "If the radiator never shows up"). A calibrated ESP stays on the
  frequency where it found the radiators when `frequency:` changes later. A
  value not near 868.35 MHz is ignored, with a warning.
- A radiator entering pairing mode no longer looks like another controller
  answering it. A paired radiator then sends one acknowledgement to its
  controller, and the ESP, which hadn't answered, went to "E3 active
  (monitoring)" and refused to pair for 5 min. An acknowledgement the ESP didn't
  cause now counts only shortly after a report, or when the report that
  confirms an answer follows it, and never while pairing.
- A radiator not heard since boot or for 20 min (switched off, out of range, or
  paired to another ID) is no longer polled once a second for 90 s after every
  boot and change; its next report is answered with the change.
- Nothing is sent before the stored frequency correction is in (30 s after
  boot). With `listen_after_boot` below that, the first polls went out at the
  module's own offset, where the radiators didn't hear them.
- "Unconfigured devices heard" drops a radiator as soon as it is paired; the
  frame it sent on entering pairing mode kept it listed for 30 min.
- "Controller status" says when the CC1101 isn't working (wiring), instead of
  "controlling", and "starting" in the first 30 s after boot, while nothing is
  sent yet.
- The start-up log shows the controller ID in use and where it came from,
  instead of "00000000 (learned)" before the first pairing.

## 1.0.0 (2026-11-25)

First public release. Controls CleverTouch (Touch E3) radiators without the E3:

- Climate entity per radiator (off / heat with comfort, eco and away presets /
  auto with a week schedule), room temperature, heating power, energy, radio
  signal, front panel limit, preset temperatures as numbers.
- Week schedule kept and run on the ESP, also without Home Assistant or
  Wi-Fi; editable as day texts or with a Home Assistant Schedule helper
  (blueprint). Temporary changes in auto last until the next switch point; a
  timer set on the radiator for its time.
- Works with radiators paired to an E3 (no re-pairing), and pairs new ones.
- Listens before it transmits: never while an E3 is active (heard itself, or
  noticed by a radiator acknowledging an answer the ESP didn't send); takes
  over the E3's state when it goes away.
- Several ESPs can each control their own set of radiators: another
  controller only counts when it talks to one of this ESP's radiators.
- Frequency calibration for CC1101 modules' crystal offsets, from the
  radiators' packets only.
- `listen_after_boot` (default 5 min; `0s` without an E3) and `ignore:` (device
  IDs not to list as unconfigured).
- `control_radiators: DEFAULT_ON / DEFAULT_OFF`: the "Control radiators" switch
  right after the first flash; afterwards it remembers its last state.
- Temperature offset per radiator (the E3's "offset"), taken over from an E3.
- Optional min/max temperature per radiator.
- `panels: 2` for double-panel radiators: energy under a front panel limit
  counted as 40 % front panel (limited) + 60 % back panel (an estimate from
  the radiator manual, not verified), and a "Sequential control" switch (front
  panel first, back panel as a boost).
- Pairing switch for every radiator (pairing again), which refuses a radiator
  configured with another ID or under another name.
- "Reporting" sensor per radiator: off after 20 minutes without a report.
- `temperature_unit: F`: the YAML temperatures, schedule texts, "Schedule
  status", temperature numbers (in whole °F) and room sensor in Fahrenheit.
- 12-hour times: `7:00AM` / `6:15PM` always accepted in schedules;
  `time_format: 12h` shows them that way in the texts and "Schedule status"
  (the blueprint has a matching "Time format" input).
- "Controller ID" sensor: the ID used for pairing and where it came from
  (YAML, learned from the radiators, or made from the MAC).
- "Unconfigured devices heard" lists unknown radiators and other devices, and
  frames from unknown devices are logged in readable form, for adding support.
- Energy survives restarts: written to flash after 10 Wh or 10 minutes and
  before a planned restart (a power cut can lose up to that much).
- Radiator reports in an unknown layout are logged and never answered.
- Tests of the schedule parser, units and radio frame helpers (C++) and of the
  YAML validation (Python), run by GitHub Actions together with a formatting
  check and builds of the configs.
