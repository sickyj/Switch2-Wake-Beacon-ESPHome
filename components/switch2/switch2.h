#pragma once

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/log.h"

#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif

#include <array>
#include <cstdint>
#include <string>

namespace esphome {
namespace switch2 {

// Nintendo's Bluetooth SIG company identifier.
static constexpr uint16_t NINTENDO_COMPANY_ID = 0x0553;
// Length of the Joy-Con 2 manufacturer payload (after the company ID).
static constexpr size_t PAYLOAD_LEN = 24;
// Flags AD (3) + manufacturer AD header (4) + payload (24) = 31, the legacy advert maximum.
static constexpr size_t ADV_LEN = 31;
// Index in the 31-byte advert of the byte that carries the wake flag.
static constexpr size_t WAKE_FLAG_INDEX = 16;

/// The Switch 2 Wake Beacon.
///
/// Owns the whole lifecycle so the YAML package only has to wire entities to it:
///   * persistence of the captured Joy-Con MAC + payload (ESP-IDF NVS, committed immediately);
///   * spoofing the ESP32's Bluetooth MAC before the BLE controller starts;
///   * capture mode, fed from esp32_ble_tracker's on_ble_advertise;
///   * the non-blocking burst sequence that wakes the console.
class Switch2Beacon : public Component {
 public:
  // --- configuration (set from codegen) ---
  void set_wake_flag(uint8_t flag) { this->wake_flag_ = flag; }
  void set_bursts(uint8_t bursts) { this->bursts_ = bursts; }
  void set_burst_duration(uint32_t ms) { this->burst_duration_ = ms; }
  void set_burst_gap(uint32_t ms) { this->burst_gap_ = ms; }
  void set_capture_timeout(uint32_t ms) { this->capture_timeout_ = ms; }
  void set_auto_capture(bool auto_capture) { this->auto_capture_ = auto_capture; }
  void set_legacy_keys(uint32_t mac_key, uint32_t payload_key) {
    this->legacy_mac_key_ = mac_key;
    this->legacy_payload_key_ = payload_key;
  }
#ifdef USE_TEXT_SENSOR
  void set_status_sensor(text_sensor::TextSensor *sensor) { this->status_sensor_ = sensor; }
#endif

  // --- Component ---
  void setup() override;
  void dump_config() override;
  // Must run before esp32_ble so the spoofed MAC is in place when the controller starts.
  float get_setup_priority() const override { return setup_priority::BLUETOOTH + 10.0f; }

  // --- actions ---
  /// Broadcast the wake beacon. Non-blocking; ignored if not ready or already waking.
  void wake();
  /// Start listening for a Joy-Con. Stops itself after capture_timeout.
  void start_capture();
  void stop_capture();
  /// Erase the saved Joy-Con and reboot so the factory BT MAC comes back.
  void clear();

  /// Feed every advert seen by esp32_ble_tracker here (see switch2_master.yaml).
  /// A template so it accepts whichever ESPBTDevice type the installed ESPHome uses.
  template<typename Device> void on_advertisement(const Device &device) {
    if (!this->capturing_)
      return;
    for (const auto &md : device.get_manufacturer_datas()) {
      auto uuid = md.uuid.get_uuid();
      if (uuid.len != 2 || uuid.uuid.uuid16 != NINTENDO_COMPANY_ID || md.data.size() != PAYLOAD_LEN)
        continue;
      uint64_t addr = device.address_uint64();
      std::array<uint8_t, 6> mac;
      for (int i = 0; i < 6; i++)
        mac[i] = (addr >> (8 * (5 - i))) & 0xFF;
      this->handle_capture_(mac, md.data.data(), static_cast<uint8_t>(device.get_address_type()));
      return;
    }
  }

  // --- state for entities ---
  /// True when a Joy-Con is saved AND the boot-time MAC spoof succeeded.
  bool is_ready() const { return this->has_capture_ && this->mac_spoofed_; }
  bool is_capturing() const { return this->capturing_; }
  bool is_waking() const { return this->waking_; }
  std::string get_mac_str() const;
  std::string get_payload_hex() const;

 protected:
  void handle_capture_(const std::array<uint8_t, 6> &mac, const uint8_t *payload, uint8_t addr_type);
  bool load_();
  bool load_legacy_();
  bool save_();
  void erase_();
  bool spoof_mac_();
  void build_adv_();
  void burst_(uint8_t remaining);
  void publish_status_(const char *status);

  // config
  uint8_t wake_flag_{0x81};
  uint8_t bursts_{3};
  uint32_t burst_duration_{700};
  uint32_t burst_gap_{150};
  uint32_t capture_timeout_{60000};
  bool auto_capture_{true};
  uint32_t legacy_mac_key_{0};
  uint32_t legacy_payload_key_{0};
#ifdef USE_TEXT_SENSOR
  text_sensor::TextSensor *status_sensor_{nullptr};
#endif

  // saved identity
  std::array<uint8_t, 6> mac_{};
  std::array<uint8_t, PAYLOAD_LEN> payload_{};
  bool has_capture_{false};

  // runtime
  std::array<uint8_t, ADV_LEN> adv_{};
  bool mac_spoofed_{false};
  bool capturing_{false};
  bool waking_{false};
  bool rebooting_{false};
};

}  // namespace switch2
}  // namespace esphome
