import hashlib
import inspect

from esphome import automation
import esphome.codegen as cg
from esphome.components import esp32_ble_tracker, text_sensor
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_TRIGGER_ID

CODEOWNERS = ["@sickyj"]
DEPENDENCIES = ["esp32", "esp32_ble_tracker"]

CONF_WAKE_FLAG = "wake_flag"
CONF_WAKE_BURSTS = "wake_bursts"
CONF_BURST_DURATION = "burst_duration"
CONF_BURST_GAP = "burst_gap"
CONF_ADV_INTERVAL_MIN = "advertising_interval_min"
CONF_ADV_INTERVAL_MAX = "advertising_interval_max"
CONF_CAPTURE_TIMEOUT = "capture_timeout"
CONF_AUTO_CAPTURE = "auto_capture"
CONF_SCAN_ONLY_WHEN_CAPTURING = "scan_only_when_capturing"
CONF_STATUS = "status"
CONF_ON_CAPTURE = "on_capture"
CONF_ON_CAPTURE_TIMEOUT = "on_capture_timeout"
CONF_ON_WAKE_START = "on_wake_start"
CONF_ON_WAKE_SENT = "on_wake_sent"

# v1-v2.5 stored the capture in these two `globals:` (restore_value). Their preference
# keys are derived from the ids, so the component can find and migrate them once.
LEGACY_GLOBAL_IDS = ("saved_joycon_mac", "saved_nintendo_payload")

# BLE advertising interval: 0.625 ms units, 20 ms to 10.24 s.
ADV_UNIT_MS = 0.625

switch2_ns = cg.esphome_ns.namespace("switch2")
Switch2Beacon = switch2_ns.class_("Switch2Beacon", cg.Component)

CaptureTrigger = switch2_ns.class_(
    "CaptureTrigger", automation.Trigger.template(cg.std_string)
)
CaptureTimeoutTrigger = switch2_ns.class_(
    "CaptureTimeoutTrigger", automation.Trigger.template()
)
WakeStartTrigger = switch2_ns.class_("WakeStartTrigger", automation.Trigger.template())
WakeSentTrigger = switch2_ns.class_("WakeSentTrigger", automation.Trigger.template())

WakeAction = switch2_ns.class_("WakeAction", automation.Action)
StartCaptureAction = switch2_ns.class_("StartCaptureAction", automation.Action)
StopCaptureAction = switch2_ns.class_("StopCaptureAction", automation.Action)
ClearAction = switch2_ns.class_("ClearAction", automation.Action)
IsReadyCondition = switch2_ns.class_("IsReadyCondition", automation.Condition)
IsCapturingCondition = switch2_ns.class_("IsCapturingCondition", automation.Condition)

adv_interval = cv.All(
    cv.positive_time_period_milliseconds,
    cv.Range(
        min=cv.TimePeriod(milliseconds=20), max=cv.TimePeriod(milliseconds=10240)
    ),
)


def _validate(config):
    if config[CONF_ADV_INTERVAL_MIN] > config[CONF_ADV_INTERVAL_MAX]:
        raise cv.Invalid(
            f"{CONF_ADV_INTERVAL_MIN} must not be greater than {CONF_ADV_INTERVAL_MAX}"
        )
    return config


def _trigger(trigger_class):
    return automation.validate_automation(
        {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(trigger_class)}
    )


CONFIG_SCHEMA = cv.All(
    cv.Schema(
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
            cv.Optional(CONF_ADV_INTERVAL_MIN, default="20ms"): adv_interval,
            cv.Optional(CONF_ADV_INTERVAL_MAX, default="40ms"): adv_interval,
            cv.Optional(
                CONF_CAPTURE_TIMEOUT, default="60s"
            ): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_AUTO_CAPTURE, default=True): cv.boolean,
            # Off if the board also runs bluetooth_proxy or other BLE trackers.
            cv.Optional(CONF_SCAN_ONLY_WHEN_CAPTURING, default=True): cv.boolean,
            cv.GenerateID(esp32_ble_tracker.CONF_ESP32_BLE_ID): cv.use_id(
                esp32_ble_tracker.ESP32BLETracker
            ),
            cv.Optional(CONF_STATUS): cv.use_id(text_sensor.TextSensor),
            cv.Optional(CONF_ON_CAPTURE): _trigger(CaptureTrigger),
            cv.Optional(CONF_ON_CAPTURE_TIMEOUT): _trigger(CaptureTimeoutTrigger),
            cv.Optional(CONF_ON_WAKE_START): _trigger(WakeStartTrigger),
            cv.Optional(CONF_ON_WAKE_SENT): _trigger(WakeSentTrigger),
        }
    ).extend(cv.COMPONENT_SCHEMA),
    _validate,
)


def _legacy_key(global_id: str) -> int:
    # Mirrors esphome/components/globals: md5 of the id, first 8 hex digits.
    return int(hashlib.md5(global_id.encode()).hexdigest()[:8], 16)


def _adv_units(period) -> int:
    return round(period.total_milliseconds / ADV_UNIT_MS)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    cg.add(var.set_wake_flag(config[CONF_WAKE_FLAG]))
    cg.add(var.set_bursts(config[CONF_WAKE_BURSTS]))
    cg.add(var.set_burst_duration(config[CONF_BURST_DURATION]))
    cg.add(var.set_burst_gap(config[CONF_BURST_GAP]))
    cg.add(
        var.set_adv_interval(
            _adv_units(config[CONF_ADV_INTERVAL_MIN]),
            _adv_units(config[CONF_ADV_INTERVAL_MAX]),
        )
    )
    cg.add(var.set_capture_timeout(config[CONF_CAPTURE_TIMEOUT]))
    cg.add(var.set_auto_capture(config[CONF_AUTO_CAPTURE]))
    cg.add(var.set_scan_on_demand(config[CONF_SCAN_ONLY_WHEN_CAPTURING]))
    tracker = await cg.get_variable(config[esp32_ble_tracker.CONF_ESP32_BLE_ID])
    cg.add(var.set_tracker(tracker))
    cg.add(var.set_legacy_keys(*(_legacy_key(i) for i in LEGACY_GLOBAL_IDS)))

    if CONF_STATUS in config:
        status = await cg.get_variable(config[CONF_STATUS])
        cg.add(var.set_status_sensor(status))

    for conf_key, adder, args in (
        (CONF_ON_CAPTURE, "add_on_capture_trigger", [(cg.std_string, "mac")]),
        (CONF_ON_CAPTURE_TIMEOUT, "add_on_capture_timeout_trigger", []),
        (CONF_ON_WAKE_START, "add_on_wake_start_trigger", []),
        (CONF_ON_WAKE_SENT, "add_on_wake_sent_trigger", []),
    ):
        for conf in config.get(conf_key, []):
            trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID])
            cg.add(getattr(var, adder)(trigger))
            await automation.build_automation(trigger, args, conf)


# --- actions & conditions -------------------------------------------------

PARENT_SCHEMA = automation.maybe_simple_id(
    {cv.GenerateID(): cv.use_id(Switch2Beacon)}
)


def _register_action(name, action_class):
    # Newer ESPHome wants `synchronous=` declared; older releases don't accept it.
    # These actions return straight away (the wake itself runs on the scheduler).
    kwargs = {}
    if "synchronous" in inspect.signature(automation.register_action).parameters:
        kwargs["synchronous"] = True
    return automation.register_action(name, action_class, PARENT_SCHEMA, **kwargs)


async def _parented_to_code(config, obj_id, template_arg, args):
    parent = await cg.get_variable(config[CONF_ID])
    return cg.new_Pvariable(obj_id, template_arg, parent)


for _name, _cls in (
    ("switch2.wake", WakeAction),
    ("switch2.start_capture", StartCaptureAction),
    ("switch2.stop_capture", StopCaptureAction),
    ("switch2.clear", ClearAction),
):
    _register_action(_name, _cls)(_parented_to_code)

for _name, _cls in (
    ("switch2.is_ready", IsReadyCondition),
    ("switch2.is_capturing", IsCapturingCondition),
):
    automation.register_condition(_name, _cls, PARENT_SCHEMA)(_parented_to_code)
