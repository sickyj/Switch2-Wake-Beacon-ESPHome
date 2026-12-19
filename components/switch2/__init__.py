import hashlib

import esphome.codegen as cg
from esphome.components import text_sensor
import esphome.config_validation as cv
from esphome.const import CONF_ID

CODEOWNERS = ["@sickyj"]
DEPENDENCIES = ["esp32", "esp32_ble_tracker"]

CONF_WAKE_FLAG = "wake_flag"
CONF_WAKE_BURSTS = "wake_bursts"
CONF_BURST_DURATION = "burst_duration"
CONF_BURST_GAP = "burst_gap"
CONF_CAPTURE_TIMEOUT = "capture_timeout"
CONF_AUTO_CAPTURE = "auto_capture"
CONF_STATUS = "status"

# v1-v2.5 stored the capture in these two `globals:` (restore_value). Their preference
# keys are derived from the ids, so the component can find and migrate them once.
LEGACY_GLOBAL_IDS = ("saved_joycon_mac", "saved_nintendo_payload")

switch2_ns = cg.esphome_ns.namespace("switch2")
Switch2Beacon = switch2_ns.class_("Switch2Beacon", cg.Component)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(Switch2Beacon),
        cv.Optional(CONF_WAKE_FLAG, default=0x81): cv.hex_uint8_t,
        cv.Optional(CONF_WAKE_BURSTS, default=3): cv.int_range(min=1, max=20),
        cv.Optional(
            CONF_BURST_DURATION, default="700ms"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(
            CONF_BURST_GAP, default="150ms"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(
            CONF_CAPTURE_TIMEOUT, default="60s"
        ): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_AUTO_CAPTURE, default=True): cv.boolean,
        cv.Optional(CONF_STATUS): cv.use_id(text_sensor.TextSensor),
    }
).extend(cv.COMPONENT_SCHEMA)


def _legacy_key(global_id: str) -> int:
    # Mirrors esphome/components/globals: md5 of the id, first 8 hex digits.
    return int(hashlib.md5(global_id.encode()).hexdigest()[:8], 16)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    cg.add(var.set_wake_flag(config[CONF_WAKE_FLAG]))
    cg.add(var.set_bursts(config[CONF_WAKE_BURSTS]))
    cg.add(var.set_burst_duration(config[CONF_BURST_DURATION]))
    cg.add(var.set_burst_gap(config[CONF_BURST_GAP]))
    cg.add(var.set_capture_timeout(config[CONF_CAPTURE_TIMEOUT]))
    cg.add(var.set_auto_capture(config[CONF_AUTO_CAPTURE]))
    cg.add(var.set_legacy_keys(*(_legacy_key(i) for i in LEGACY_GLOBAL_IDS)))

    if CONF_STATUS in config:
        status = await cg.get_variable(config[CONF_STATUS])
        cg.add(var.set_status_sensor(status))
