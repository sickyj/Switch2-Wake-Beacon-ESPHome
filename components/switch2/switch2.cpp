#include "switch2.h"

#include "esphome/components/esp32_ble/ble.h"
#include "esphome/core/application.h"
#include "esphome/core/preferences.h"

#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <esp_gap_ble_api.h>  // esp_ble_gap_* advertising APIs
#include <esp_mac.h>          // esp_iface_mac_addr_set(), ESP_MAC_BT
#include <nvs.h>

namespace esphome {
namespace switch2 {

static const char *const TAG = "switch2";

// Storage layout is shared with the community fix in PR #10 (icho911), so devices that ran
// that build keep their capture: own NVS namespace, MAC as "AA:BB:CC:DD:EE:FF", payload as hex.
static const char *const NVS_NAMESPACE = "switch2_wake";
static const char *const NVS_KEY_MAC = "mac";
static const char *const NVS_KEY_PAYLOAD = "payload";

// Legacy v1-v2.5 storage: `globals:` with restore_value, std::string, default 63-char limit.
static constexpr uint32_t LEGACY_GLOBAL_STRING_SALT = 1944399030U;
static constexpr size_t LEGACY_GLOBAL_STRING_SIZE = 64;

// Timeout names (one scheduler slot each, so a re-trigger replaces rather than stacks).
static const char *const TIMEOUT_CAPTURE = "capture";
static const char *const TIMEOUT_BURST = "burst";
static const char *const TIMEOUT_REBOOT = "reboot";
static const char *const TIMEOUT_SCAN_STOP = "scan_stop";

static esp_ble_adv_params_t adv_params = {
    .adv_int_min = 0x0020,  // overwritten from config in wake()
    .adv_int_max = 0x0040,
    .adv_type = ADV_TYPE_NONCONN_IND,
    // PUBLIC: the controller already wears the Joy-Con MAC (spoofed in setup()).
    .own_addr_type = BLE_ADDR_TYPE_PUBLIC,
    .peer_addr = {0, 0, 0, 0, 0, 0},
    .peer_addr_type = BLE_ADDR_TYPE_PUBLIC,
    .channel_map = ADV_CHNL_ALL,
    .adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY,
};

// ---------------------------------------------------------------------------
// helpers

static bool parse_mac(const std::string &str, std::array<uint8_t, 6> &out) {
  if (str.length() != 17)
    return false;
  unsigned int b[6];
  if (sscanf(str.c_str(), "%2x:%2x:%2x:%2x:%2x:%2x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6)
    return false;
  for (int i = 0; i < 6; i++)
    out[i] = static_cast<uint8_t>(b[i]);
  return true;
}

static int hex_nibble(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

static bool parse_payload(const std::string &hex, std::array<uint8_t, PAYLOAD_LEN> &out) {
  if (hex.length() != PAYLOAD_LEN * 2)
    return false;
  for (size_t i = 0; i < PAYLOAD_LEN; i++) {
    int hi = hex_nibble(hex[2 * i]);
    int lo = hex_nibble(hex[2 * i + 1]);
    if (hi < 0 || lo < 0)
      return false;
    out[i] = static_cast<uint8_t>((hi << 4) | lo);
  }
  return true;
}

static std::string nvs_read_str(nvs_handle_t handle, const char *key) {
  size_t len = 0;
  if (nvs_get_str(handle, key, nullptr, &len) != ESP_OK || len == 0)
    return {};
  std::string buf(len, '\0');
  if (nvs_get_str(handle, key, &buf[0], &len) != ESP_OK)
    return {};
  buf.resize(strnlen(buf.c_str(), len));
  return buf;
}

// ---------------------------------------------------------------------------
// Component

void Switch2Beacon::setup() {
  // The tracker is built with continuous scanning on; when scanning on demand, turn that off
  // before it gets a chance to start (it starts in loop(), once the BLE stack is up).
  // start_capture() below turns it back on if this boot captures.
  if (this->scan_on_demand_ && this->tracker_ != nullptr)
    this->tracker_->set_scan_continuous(false);

  if (this->load_() || this->load_legacy_()) {
    this->has_capture_ = true;
    this->build_adv_();
    this->spoof_mac_();
  } else {
    ESP_LOGI(TAG, "No saved Joy-Con - running with the factory BT MAC.");
  }

  if (this->is_ready()) {
    this->publish_status_("Ready");
  } else if (this->has_capture_) {
    this->publish_status_("Not ready - MAC spoof failed (see logs)");
  } else if (this->auto_capture_) {
    ESP_LOGI(TAG, "Starting automatic capture.");
    this->start_capture();
  } else {
    this->publish_status_("No Joy-Con saved - enable Capture Mode");
  }
}

void Switch2Beacon::dump_config() {
  ESP_LOGCONFIG(TAG, "Switch 2 Wake Beacon:");
  ESP_LOGCONFIG(TAG, "  Wake flag: 0x%02X", this->wake_flag_);
  ESP_LOGCONFIG(TAG, "  Bursts: %u x %" PRIu32 " ms (gap %" PRIu32 " ms)", this->bursts_, this->burst_duration_,
                this->burst_gap_);
  ESP_LOGCONFIG(TAG, "  Advertising interval: %.2f-%.2f ms", this->adv_interval_min_ * 0.625f,
                this->adv_interval_max_ * 0.625f);
  ESP_LOGCONFIG(TAG, "  Capture timeout: %" PRIu32 " ms, auto capture: %s", this->capture_timeout_,
                YESNO(this->auto_capture_));
  ESP_LOGCONFIG(TAG, "  BLE scanning: %s", this->scan_on_demand_ ? "only while capturing" : "left to esp32_ble_tracker");
  ESP_LOGCONFIG(TAG, "  Saved Joy-Con: %s", this->has_capture_ ? this->get_mac_str().c_str() : "none");
  ESP_LOGCONFIG(TAG, "  MAC spoofed: %s", YESNO(this->mac_spoofed_));
}

// ---------------------------------------------------------------------------
// actions

void Switch2Beacon::wake() {
  if (!this->is_ready()) {
    ESP_LOGW(TAG, "Not ready - capture a Joy-Con first (and the MAC spoof must succeed).");
    this->publish_status_("Cannot wake - not ready");
    return;
  }
  if (this->waking_) {
    ESP_LOGD(TAG, "Wake already in progress - ignoring press.");
    return;
  }
  esp_err_t err = esp_ble_gap_config_adv_data_raw(this->adv_.data(), this->adv_.size());
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Setting advert data failed: %s", esp_err_to_name(err));
    this->publish_status_("Wake failed - BLE error");
    return;
  }
  adv_params.adv_int_min = this->adv_interval_min_;
  adv_params.adv_int_max = this->adv_interval_max_;
  this->waking_ = true;
  ESP_LOGI(TAG, "Broadcasting Switch 2 wake beacon.");
  for (auto *t : this->wake_start_triggers_)
    t->trigger();
  this->publish_status_("Broadcasting wake beacon...");
  // Give the controller a moment to take the advert data before the first burst.
  this->set_timeout(TIMEOUT_BURST, 20, [this]() { this->burst_(this->bursts_); });
}

void Switch2Beacon::burst_(uint8_t remaining) {
  if (remaining == 0) {
    this->waking_ = false;
    ESP_LOGI(TAG, "Wake beacon finished.");
    this->publish_status_("Wake beacon sent");
    for (auto *t : this->wake_sent_triggers_)
      t->trigger();
    return;
  }
  esp_err_t err = esp_ble_gap_start_advertising(&adv_params);
  if (err != ESP_OK)
    ESP_LOGW(TAG, "Start advertising failed: %s", esp_err_to_name(err));
  // Several spaced bursts survive a missed scan window on the console better than one long one.
  this->set_timeout(TIMEOUT_BURST, this->burst_duration_, [this, remaining]() {
    esp_ble_gap_stop_advertising();
    this->set_timeout(TIMEOUT_BURST, this->burst_gap_, [this, remaining]() { this->burst_(remaining - 1); });
  });
}

void Switch2Beacon::start_capture() {
  if (this->rebooting_)
    return;
  this->capturing_ = true;
  this->start_scanning_();
  ESP_LOGI(TAG, "Capture mode on - hold Home on the Joy-Con.");
  this->publish_status_("Capture Mode ON - hold Home on the Joy-Con...");
  this->set_timeout(TIMEOUT_CAPTURE, this->capture_timeout_, [this]() {
    if (!this->capturing_)
      return;
    this->capturing_ = false;
    this->stop_scanning_();
    ESP_LOGW(TAG, "Capture timed out - no Joy-Con found.");
    this->publish_status_("Capture timed out - no Joy-Con found");
    for (auto *t : this->capture_timeout_triggers_)
      t->trigger();
  });
}

void Switch2Beacon::stop_capture() {
  if (!this->capturing_)
    return;
  this->capturing_ = false;
  this->cancel_timeout(TIMEOUT_CAPTURE);
  this->stop_scanning_();
  this->publish_status_("Capture cancelled");
}

void Switch2Beacon::clear() {
  this->capturing_ = false;
  this->cancel_timeout(TIMEOUT_CAPTURE);
  this->stop_scanning_();
  this->erase_();
  this->has_capture_ = false;
  this->rebooting_ = true;
  ESP_LOGI(TAG, "Saved Joy-Con cleared - rebooting to restore the factory BT MAC.");
  this->publish_status_("Data cleared - rebooting to restore real MAC");
  this->set_timeout(TIMEOUT_REBOOT, 500, []() { App.safe_reboot(); });
}

void Switch2Beacon::handle_capture_(const std::array<uint8_t, 6> &mac, const uint8_t *payload, uint8_t addr_type) {
  this->capturing_ = false;
  this->cancel_timeout(TIMEOUT_CAPTURE);
  this->stop_scanning_();
  this->mac_ = mac;
  memcpy(this->payload_.data(), payload, PAYLOAD_LEN);
  this->has_capture_ = true;

  std::string mac_str = this->get_mac_str();
  std::string payload_hex = this->get_payload_hex();
  ESP_LOGI(TAG, "Captured Joy-Con %s (address type %u), payload %s", mac_str.c_str(), addr_type,
           payload_hex.c_str());
  if (addr_type != BLE_ADDR_TYPE_PUBLIC)
    ESP_LOGW(TAG, "This advert used a non-public address; the beacon replays it as public, which may not wake "
                  "the console.");

  for (auto *t : this->capture_triggers_)
    t->trigger(mac_str);

  if (!this->save_()) {
    this->publish_status_("Captured, but saving failed - see logs");
    return;
  }
  // The MAC can only be swapped before the BLE controller starts, so reboot to apply it.
  // Deferred (not inline in the scan callback) and via safe_reboot so the API/logs flush.
  this->rebooting_ = true;
  this->publish_status_("Captured Joy-Con - rebooting to apply MAC");
  this->set_timeout(TIMEOUT_REBOOT, 500, []() { App.safe_reboot(); });
}

// ---------------------------------------------------------------------------
// scanning

void Switch2Beacon::start_scanning_() {
  if (!this->scan_on_demand_ || this->tracker_ == nullptr)
    return;
  this->cancel_timeout(TIMEOUT_SCAN_STOP);
  // With continuous on, the tracker starts (or restarts) the scan itself as soon as it's idle and
  // the BLE stack is up, which covers boot-time capture. Kick it now only if it can start now.
  this->tracker_->set_scan_continuous(true);
  if (esp32_ble::global_ble != nullptr && esp32_ble::global_ble->is_active() &&
      this->tracker_->get_scanner_state() == esp32_ble_tracker::ScannerState::IDLE) {
    this->tracker_->start_scan();
  }
  ESP_LOGD(TAG, "BLE scanning on for capture.");
}

void Switch2Beacon::stop_scanning_() {
  if (!this->scan_on_demand_ || this->tracker_ == nullptr)
    return;
  auto state = this->tracker_->get_scanner_state();
  if (state == esp32_ble_tracker::ScannerState::RUNNING || state == esp32_ble_tracker::ScannerState::FAILED) {
    this->tracker_->stop_scan();
  } else {
    // Idle or stopping: just don't restart. A scan that is still starting can't be stopped yet,
    // so check back once it has come up.
    this->tracker_->set_scan_continuous(false);
    if (state == esp32_ble_tracker::ScannerState::STARTING) {
      this->set_timeout(TIMEOUT_SCAN_STOP, 2000, [this]() {
        if (!this->capturing_ && this->tracker_->get_scanner_state() == esp32_ble_tracker::ScannerState::RUNNING)
          this->tracker_->stop_scan();
      });
    }
  }
  ESP_LOGD(TAG, "BLE scanning off.");
}

// ---------------------------------------------------------------------------
// persistence

bool Switch2Beacon::load_() {
  nvs_handle_t handle;
  if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK)
    return false;  // namespace doesn't exist yet: nothing saved
  std::string mac = nvs_read_str(handle, NVS_KEY_MAC);
  std::string payload = nvs_read_str(handle, NVS_KEY_PAYLOAD);
  nvs_close(handle);
  if (mac.empty() && payload.empty())
    return false;
  if (!parse_mac(mac, this->mac_) || !parse_payload(payload, this->payload_)) {
    ESP_LOGE(TAG, "Saved Joy-Con data is corrupt (MAC '%s', payload length %u) - ignoring it.", mac.c_str(),
             (unsigned) payload.length());
    return false;
  }
  ESP_LOGI(TAG, "Loaded saved Joy-Con %s", mac.c_str());
  return true;
}

bool Switch2Beacon::load_legacy_() {
  // v1-v2.5 kept the capture in two restore_value globals. Those rarely survived the capture
  // reboot, but when they did, carry them over once so the device stays ready after upgrading.
  if (this->legacy_mac_key_ == 0)
    return false;
  auto read = [](uint32_t key) -> std::string {
    uint8_t buf[LEGACY_GLOBAL_STRING_SIZE];
    auto pref = global_preferences->make_preference<uint8_t[LEGACY_GLOBAL_STRING_SIZE]>(LEGACY_GLOBAL_STRING_SALT ^
                                                                                           key);
    if (!pref.load(&buf) || buf[0] >= LEGACY_GLOBAL_STRING_SIZE)
      return {};
    return std::string(reinterpret_cast<const char *>(buf + 1), buf[0]);
  };
  std::string mac = read(this->legacy_mac_key_);
  std::string payload = read(this->legacy_payload_key_);
  if (!parse_mac(mac, this->mac_) || !parse_payload(payload, this->payload_))
    return false;
  ESP_LOGI(TAG, "Migrated saved Joy-Con %s from the v2 globals storage.", mac.c_str());
  this->save_();
  return true;
}

bool Switch2Beacon::save_() {
  nvs_handle_t handle;
  esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "nvs_open failed: %s", esp_err_to_name(err));
    return false;
  }
  std::string mac = this->get_mac_str();
  std::string payload = this->get_payload_hex();
  err = nvs_set_str(handle, NVS_KEY_MAC, mac.c_str());
  if (err == ESP_OK)
    err = nvs_set_str(handle, NVS_KEY_PAYLOAD, payload.c_str());
  // Commit now: the reboot that follows a capture must not race a deferred flash write.
  if (err == ESP_OK)
    err = nvs_commit(handle);
  nvs_close(handle);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Saving the Joy-Con failed: %s", esp_err_to_name(err));
    return false;
  }
  ESP_LOGI(TAG, "Saved Joy-Con to flash.");
  return true;
}

void Switch2Beacon::erase_() {
  nvs_handle_t handle;
  if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK)
    return;
  nvs_erase_all(handle);
  nvs_commit(handle);
  nvs_close(handle);
  // Also drop any legacy copy, or the next boot would migrate it straight back.
  if (this->legacy_mac_key_ != 0) {
    uint8_t empty[LEGACY_GLOBAL_STRING_SIZE] = {0};
    for (uint32_t key : {this->legacy_mac_key_, this->legacy_payload_key_}) {
      auto pref = global_preferences->make_preference<uint8_t[LEGACY_GLOBAL_STRING_SIZE]>(LEGACY_GLOBAL_STRING_SALT ^
                                                                                             key);
      pref.save(&empty);
    }
    global_preferences->sync();
  }
}

// ---------------------------------------------------------------------------
// radio

bool Switch2Beacon::spoof_mac_() {
  esp_err_t err = esp_iface_mac_addr_set(this->mac_.data(), ESP_MAC_BT);
  this->mac_spoofed_ = err == ESP_OK;
  if (this->mac_spoofed_) {
    ESP_LOGI(TAG, "BT MAC spoofed to %s", this->get_mac_str().c_str());
  } else {
    ESP_LOGE(TAG, "BT MAC spoof failed: %s", esp_err_to_name(err));
  }
  return this->mac_spoofed_;
}

void Switch2Beacon::build_adv_() {
  // 02 01 06       Flags AD: LE General Discoverable, BR/EDR not supported
  // 1B FF 53 05    Manufacturer-specific AD, length 27, company 0x0553 (little-endian)
  static const uint8_t header[7] = {0x02, 0x01, 0x06, 0x1B, 0xFF, 0x53, 0x05};
  memcpy(this->adv_.data(), header, sizeof(header));
  memcpy(this->adv_.data() + sizeof(header), this->payload_.data(), PAYLOAD_LEN);
  this->adv_[WAKE_FLAG_INDEX] = this->wake_flag_;
}

// ---------------------------------------------------------------------------
// state

std::string Switch2Beacon::get_mac_str() const {
  if (!this->has_capture_)
    return {};
  char buf[18];
  snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", this->mac_[0], this->mac_[1], this->mac_[2],
           this->mac_[3], this->mac_[4], this->mac_[5]);
  return buf;
}

std::string Switch2Beacon::get_payload_hex() const {
  if (!this->has_capture_)
    return {};
  char buf[PAYLOAD_LEN * 2 + 1];
  for (size_t i = 0; i < PAYLOAD_LEN; i++)
    snprintf(buf + 2 * i, 3, "%02X", this->payload_[i]);
  return buf;
}

void Switch2Beacon::publish_status_(const char *status) {
#ifdef USE_TEXT_SENSOR
  if (this->status_sensor_ != nullptr)
    this->status_sensor_->publish_state(status);
#endif
}

}  // namespace switch2
}  // namespace esphome
