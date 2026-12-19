# Changelog

All notable changes are documented here. This project uses [semantic versioning](https://semver.org/).
See the [GitHub releases](https://github.com/sickyj/Switch2-Wake-Beacon-ESPHome/releases) for the full notes.

## [3.0.0](https://github.com/sickyj/Switch2-Wake-Beacon-ESPHome/releases/tag/v3.0.0)
- **Fix: captured Joy‑Con lost on reboot** ([#11](https://github.com/sickyj/Switch2-Wake-Beacon-ESPHome/issues/11)).
  The capture rebooted with `esp_restart()` before ESPHome's deferred preference write reached
  flash. The capture is now committed to NVS immediately, and the reboot is a deferred
  `safe_reboot()`. Storage matches [#10](https://github.com/sickyj/Switch2-Wake-Beacon-ESPHome/pull/10),
  so devices that ran that fix keep their capture; a v2 capture that did persist is migrated once.
- **Refactor:** capture, storage, MAC spoof and the wake sequence moved out of YAML lambdas into a
  `Switch2Beacon` component. The package is now just entities wired to `id(switch2_beacon)`.
  Entity names and substitutions are unchanged, so Home Assistant entity IDs stay the same.
- MAC spoof now runs in the component's `setup()` ahead of `esp32_ble`, not in `on_boot`.
- Wake no longer blocks: bursts run on the scheduler, and a second press while waking is ignored.
- Capture no longer blocks the BLE callback with `delay()`, uses `address_uint64()` instead of
  string round‑tripping, warns if the Joy‑Con advertised from a non‑public address, and
  validates the saved MAC/payload on load (hex‑checked, exact length).
- **Clear Saved Data** also uses `safe_reboot()`, so the wipe is guaranteed to stick.
- Capture Mode's state follows the component, so it turns itself off on capture or timeout.
- **Native automations:** actions `switch2.wake`, `switch2.start_capture`, `switch2.stop_capture`,
  `switch2.clear`; conditions `switch2.is_ready`, `switch2.is_capturing`; triggers `on_wake_start`,
  `on_wake_sent`, `on_capture` (with `mac`) and `on_capture_timeout`. The package uses them itself.
- **BLE scanning only while capturing** (`scan_only_when_capturing`, default on). The tracker
  previously scanned non-stop although only capture needs it; on the classic ESP32 that
  time-shares the one radio with Wi‑Fi. Turn it off if the board also runs `bluetooth_proxy`.
- **Tunable wake timing:** new `burst_duration`, `burst_gap`, `adv_interval_min` and
  `adv_interval_max` substitutions (defaults match v2: 700 ms, 150 ms, 20–40 ms).
- Docs: triggering the wake over HTTP (`web_server`) without Home Assistant.
- **Breaking (custom configs only):** the `switch2::spoof_bt_mac()`/`prepare_wake_adv()`/
  `arm_wake()` free functions and the `saved_*` globals are gone; use the
  `switch2.*` actions (or `id(switch2_beacon).wake()` etc.) instead. Configs that just import the package need no changes.

## [2.5.0](https://github.com/sickyj/Switch2-Wake-Beacon-ESPHome/releases/tag/v2.5.0)
- **Docs compliance / no more `secrets.yaml`.** ESPHome forbids `!secret` in remote packages,
  so the shared config no longer bakes in Wi‑Fi. The device now provisions Wi‑Fi at runtime
  via **Improv** (USB) or its captive portal — the one‑line install needs no `secrets.yaml`.
- Hard‑coding Wi‑Fi is still supported by adding your own `wifi:` block.

## [2.4.0](https://github.com/sickyj/Switch2-Wake-Beacon-ESPHome/releases/tag/v2.4.0)
- Build the wake advertisement **once at boot** instead of rebuilding it on every burst;
  the wake path is now just arm → start/stop.
- **Ready** now reflects whether the MAC spoof actually succeeded, not just that a MAC is saved.
- New `scan_active` substitution (default `false`) + troubleshooting note for controllers
  that only expose data in a scan response.
- CI: cancel superseded in-progress runs (`concurrency`).
- Docs: simplified install — a single `packages:` import now pulls in the component, wake
  logic, Wi‑Fi/API/OTA, and the framework.

## [2.3.0](https://github.com/sickyj/Switch2-Wake-Beacon-ESPHome/releases/tag/v2.3.0)
- Add a **Ready** binary sensor — on once a Joy-Con is captured (the device can wake).
- CI now also validates the example `esp-home.yaml` (remote import path), not just the local build.

## [2.2.0](https://github.com/sickyj/Switch2-Wake-Beacon-ESPHome/releases/tag/v2.2.0)
- **Automatic capture on first boot** when nothing is saved — hands-off setup (`auto_capture`, default on).
- Capture Mode moved to the advanced/hidden controls (re-capture only).

## [2.1.0](https://github.com/sickyj/Switch2-Wake-Beacon-ESPHome/releases/tag/v2.1.0)
- **Advanced mode**: destructive/rarely-needed entities hidden by default (`hide_advanced`).
- `dashboard_import` for one-click adopt from the ESPHome dashboard.
- `esphome.project` for Home Assistant update notifications.

## [2.0.0](https://github.com/sickyj/Switch2-Wake-Beacon-ESPHome/releases/tag/v2.0.0)
- **Removed `custom_mac.h`**: the C++ MAC-spoof now ships as a remote external component
  (`components/switch2/`). Install is pure YAML — no local files.
- **Breaking:** replace the local header with an `external_components:` block.

## [1.0.0](https://github.com/sickyj/Switch2-Wake-Beacon-ESPHome/releases/tag/v1.0.0)
- First tagged release: capture a Joy-Con and wake the Switch 2 from Home Assistant.
- Capture auto-timeout, 3-burst wake, MAC-parse validation, tunable substitutions, CI build.
