"""Listening and link-test tool for Purmo / LVI 868 MHz devices (Touch E3
family, TempCo RF Control remotes and their receivers), with a CC1101.

Listens, decodes and lists what it hears. Two tests transmit, only while the
"Autoriser l'émission" switch is on (always off after a restart)."""

import gzip
from pathlib import Path

import esphome.codegen as cg
from esphome.components.http_request.ota import OtaHttpRequestComponent
from esphome.components import button, cc1101, select, sensor, switch, text, text_sensor, time, update, web_server_base
import esphome.config_validation as cv
from esphome.const import (
    CONF_ID,
    CONF_INTERNAL,
    CONF_NAME,
    ENTITY_CATEGORY_CONFIG,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_TOTAL_INCREASING,
)

CODEOWNERS = []
DEPENDENCIES = ["cc1101", "network"]
AUTO_LOAD = ["button", "select", "sensor", "switch", "text", "text_sensor", "web_server_base"]

CONF_CC1101_ID = "cc1101_id"
CONF_WEB_SERVER_BASE_ID = "web_server_base_id"
CONF_WEB_ID = "web_id"
CONF_TIME_ID = "time_id"
CONF_UPDATE_ID = "update_id"
CONF_OTA_ID = "ota_id"
CONF_GITHUB_REPO = "github_repo"
APP_FILE = Path(__file__).parent / "app.html"

ns = cg.esphome_ns.namespace("tempco_probe")
TempcoProbe = ns.class_("TempcoProbe", cg.Component)
TempcoWeb = ns.class_("TempcoWeb", cg.Component)
ProbeSelect = ns.class_("ProbeSelect", select.Select)
ProbeCrcSwitch = ns.class_("ProbeCrcSwitch", switch.Switch)
ProbeTxSwitch = ns.class_("ProbeTxSwitch", switch.Switch)
ProbeIdText = ns.class_("ProbeIdText", text.Text)
ProbeButton = ns.class_("ProbeButton", button.Button)
ButtonKind = ns.enum("ButtonKind")

# Must match TempcoProbe::presets() in tempco_probe.cpp, in the same order.
PRESET_OPTIONS = [
    "E3 : 868,35 MHz, 38,4 kBd",
    "868,30 MHz, 38,4 kBd",
    "868,35 MHz, 19,2 kBd",
    "868,30 MHz, 9,6 kBd",
    "868,30 MHz, 4,8 kBd",
]

BUTTONS = {
    "poll": ("Tester : interroger le récepteur", "BUTTON_POLL", "mdi:radar"),
    "replay": ("Tester : rejouer la dernière trame", "BUTTON_REPLAY", "mdi:replay"),
    "take_link": ("Reprendre les IDs du dernier échange", "BUTTON_TAKE_LINK", "mdi:content-copy"),
    "summary": ("Écrire le récapitulatif dans le journal", "BUTTON_SUMMARY", "mdi:format-list-bulleted"),
}


def _named(name, internal=False):
    # The tests and radio settings are in the app; only the counters go to
    # Home Assistant (MQTT), unless the YAML says otherwise.
    d = {CONF_NAME: name}
    if internal:
        d[CONF_INTERNAL] = True
    return d


CONFIG_SCHEMA = cv.All(
    cv.only_on_esp32,
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(TempcoProbe),
            cv.GenerateID(CONF_CC1101_ID): cv.use_id(cc1101.CC1101Component),
            cv.GenerateID(CONF_WEB_ID): cv.declare_id(TempcoWeb),
            cv.GenerateID(CONF_WEB_SERVER_BASE_ID): cv.use_id(web_server_base.WebServerBase),
            cv.Optional(CONF_TIME_ID): cv.use_id(time.RealTimeClock),
            # Online update (update: platform http_request), checked and installed from the app.
            cv.Optional(CONF_UPDATE_ID): cv.use_id(update.UpdateEntity),
            # http_request OTA: lets the app install a chosen version (older ones too).
            cv.Optional(CONF_OTA_ID): cv.use_id(OtaHttpRequestComponent),
            cv.Optional(CONF_GITHUB_REPO, default="fquillerier/esphome-clevertouch-radio"): cv.string_strict,
            cv.Optional("devices", default=_named("Appareils entendus")): text_sensor.text_sensor_schema(
                icon="mdi:radiator"
            ),
            cv.Optional("last_frame", default=_named("Dernière trame", internal=True)): text_sensor.text_sensor_schema(
                icon="mdi:message-text"
            ),
            cv.Optional("test_result", default=_named("Résultat du test", internal=True)): text_sensor.text_sensor_schema(
                icon="mdi:clipboard-check"
            ),
            cv.Optional("valid_frames", default=_named("Trames reconnues")): sensor.sensor_schema(
                accuracy_decimals=0,
                icon="mdi:counter",
                state_class=STATE_CLASS_TOTAL_INCREASING,
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
            cv.Optional("other_frames", default=_named("Trames d'un autre format")): sensor.sensor_schema(
                accuracy_decimals=0,
                icon="mdi:help-network",
                state_class=STATE_CLASS_TOTAL_INCREASING,
                entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            ),
            cv.Optional("radio_preset", default=_named("Réglage radio", internal=True)): select.select_schema(
                ProbeSelect, icon="mdi:tune", entity_category=ENTITY_CATEGORY_CONFIG
            ),
            cv.Optional("radio_crc", default=_named("Filtre CRC radio", internal=True)): switch.switch_schema(
                ProbeCrcSwitch, icon="mdi:filter", entity_category=ENTITY_CATEGORY_CONFIG
            ),
            cv.Optional("allow_transmit", default=_named("Autoriser l'émission", internal=True)): switch.switch_schema(
                ProbeTxSwitch, icon="mdi:radio-tower", default_restore_mode="RESTORE_DEFAULT_ON"
            ),
            cv.Optional("emitter_id", default=_named("ID émetteur (télécommande)", internal=True)): text.text_schema(
                ProbeIdText, mode="TEXT", icon="mdi:remote"
            ),
            cv.Optional("target_id", default=_named("ID récepteur (radiateur)", internal=True)): text.text_schema(
                ProbeIdText, mode="TEXT", icon="mdi:radiator"
            ),
            **{
                cv.Optional(key, default=_named(name, internal=True)): button.button_schema(ProbeButton, icon=icon)
                for key, (name, _, icon) in BUTTONS.items()
            },
        }
    ).extend(cv.COMPONENT_SCHEMA),
)


async def to_code(config):
    probe = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(probe, config)
    cg.add(probe.set_radio(await cg.get_variable(config[CONF_CC1101_ID])))
    cg.add(probe.set_devices_sensor(await text_sensor.new_text_sensor(config["devices"])))
    cg.add(probe.set_last_frame_sensor(await text_sensor.new_text_sensor(config["last_frame"])))
    cg.add(probe.set_result_sensor(await text_sensor.new_text_sensor(config["test_result"])))
    cg.add(probe.set_valid_sensor(await sensor.new_sensor(config["valid_frames"])))
    cg.add(probe.set_other_sensor(await sensor.new_sensor(config["other_frames"])))

    sel = await select.new_select(config["radio_preset"], options=PRESET_OPTIONS)
    cg.add(sel.set_probe(probe))
    cg.add(probe.set_preset_select(sel))

    crc = await switch.new_switch(config["radio_crc"])
    cg.add(crc.set_probe(probe))
    cg.add(probe.set_crc_switch(crc))

    tx = await switch.new_switch(config["allow_transmit"])
    cg.add(tx.set_probe(probe))
    cg.add(probe.set_tx_switch(tx))

    emitter = await text.new_text(config["emitter_id"], max_length=16)
    cg.add(emitter.set_probe(probe))
    cg.add(probe.set_emitter_text(emitter))
    target = await text.new_text(config["target_id"], max_length=16)
    cg.add(target.set_probe(probe))
    cg.add(probe.set_target_text(target))

    for key, (_, kind, _) in BUTTONS.items():
        btn = await button.new_button(config[key])
        cg.add(btn.set_probe(probe, getattr(ButtonKind, kind)))

    # The app page, gzipped into the firmware.
    gz = gzip.compress(APP_FILE.read_bytes(), compresslevel=9, mtime=0)
    data = ",".join(str(b) for b in gz)
    cg.add_global(cg.RawStatement(f"static const uint8_t TEMPCO_APP_GZ[{len(gz)}] = {{{data}}};"))
    base = await cg.get_variable(config[CONF_WEB_SERVER_BASE_ID])
    web = cg.new_Pvariable(config[CONF_WEB_ID], base)
    await cg.register_component(web, {})
    cg.add(web.set_probe(probe))
    cg.add(web.set_app(cg.RawExpression("TEMPCO_APP_GZ"), len(gz)))
    # Password chosen in the app, applied by TempcoWeb at runtime.
    cg.add_define("USE_WEBSERVER_AUTH")
    cg.add(web.set_repo(config[CONF_GITHUB_REPO]))
    if CONF_OTA_ID in config:
        cg.add_define("TEMPCO_OTA_HTTP")
        cg.add(web.set_ota(await cg.get_variable(config[CONF_OTA_ID])))
    if CONF_UPDATE_ID in config:
        cg.add(web.set_update(await cg.get_variable(config[CONF_UPDATE_ID])))
    if CONF_TIME_ID in config:
        cg.add(probe.set_time(await cg.get_variable(config[CONF_TIME_ID])))
