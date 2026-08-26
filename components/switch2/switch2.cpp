#include "switch2.h"

#include "esphome/core/log.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <esp_mac.h>            // esp_iface_mac_addr_set(), ESP_MAC_BT
#include <esp_gap_ble_api.h>    // esp_ble_gap_* advertising APIs
#include <nvs_flash.h>
#include <nvs.h>

namespace esphome {
namespace switch2 {

static const char *const TAG = "switch2";

// Own NVS namespace, kept separate from ESPHome's own "esphome" NVS
// namespace and from the WiFi stack's "nvs" partition usage.
static const char *const NVS_NAMESPACE = "switch2_wake";
static const char *const NVS_KEY_MAC = "mac";
static const char *const NVS_KEY_PAYLOAD = "payload";

// Built once at boot; replayed on every wake so nothing is rebuilt per burst.
static uint8_t s_adv[31];
static bool s_adv_ready = false;
static bool s_mac_spoofed = false;

static esp_ble_adv_params_t s_adv_params = {
    .adv_int_min = 0x0020,
    .adv_int_max = 0x0040,
    .adv_type = ADV_TYPE_NONCONN_IND,
    .own_addr_type = BLE_ADDR_TYPE_PUBLIC,
    .peer_addr = {0, 0, 0, 0, 0, 0},
    .peer_addr_type = BLE_ADDR_TYPE_PUBLIC,
    .channel_map = ADV_CHNL_ALL,
    .adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY,
};

bool spoof_bt_mac(const std::string &mac_str) {
  s_mac_spoofed = false;
  if (mac_str.length() != 17) {
    ESP_LOGI(TAG, "No saved MAC - running with the real hardware MAC.");
    return false;
  }

  uint8_t mac[6];
  int parsed = sscanf(mac_str.c_str(), "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx", &mac[0], &mac[1], &mac[2],
                      &mac[3], &mac[4], &mac[5]);
  if (parsed != 6) {
    ESP_LOGE(TAG, "Saved MAC failed to parse (%d/6) - skipping spoof.", parsed);
    return false;
  }

  esp_err_t err = esp_iface_mac_addr_set(mac, ESP_MAC_BT);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "Hardware MAC spoofing failed with error: %d", err);
    return false;
  }
  ESP_LOGI(TAG, "Hardware BT MAC successfully spoofed to Joy-Con MAC!");
  s_mac_spoofed = true;
  return true;
}

bool prepare_wake_adv(const std::string &payload_hex, uint8_t flag_byte) {
  s_adv_ready = false;
  if (payload_hex.length() < 48) {
    return false;
  }

  static const uint8_t header[7] = {0x02, 0x01, 0x06, 0x1B, 0xFF, 0x53, 0x05};
  memcpy(s_adv, header, sizeof(header));

  for (int i = 0; i < 24; i++) {
    s_adv[7 + i] = (uint8_t) strtol(payload_hex.substr(i * 2, 2).c_str(), nullptr, 16);
  }
  s_adv[16] = flag_byte;

  s_adv_ready = true;
  ESP_LOGI(TAG, "Wake advertisement prepared.");
  return true;
}

bool can_wake() { return s_adv_ready && s_mac_spoofed; }

void arm_wake() { esp_ble_gap_config_adv_data_raw(s_adv, sizeof(s_adv)); }
void start_wake() { esp_ble_gap_start_advertising(&s_adv_params); }
void stop_wake() { esp_ble_gap_stop_advertising(); }

void save_capture(const std::string &mac_str, const std::string &payload_hex) {
  nvs_handle_t handle;
  esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "save_capture: nvs_open failed: %s", esp_err_to_name(err));
    return;
  }
  err = nvs_set_str(handle, NVS_KEY_MAC, mac_str.c_str());
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "save_capture: nvs_set_str(mac) failed: %s", esp_err_to_name(err));
  }
  err = nvs_set_str(handle, NVS_KEY_PAYLOAD, payload_hex.c_str());
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "save_capture: nvs_set_str(payload) failed: %s", esp_err_to_name(err));
  }
  err = nvs_commit(handle);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "save_capture: nvs_commit failed: %s", esp_err_to_name(err));
  } else {
    ESP_LOGI(TAG, "save_capture: committed to NVS successfully.");
  }
  nvs_close(handle);
}

bool load_capture(std::string &mac_str, std::string &payload_hex) {
  nvs_handle_t handle;
  esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
  if (err != ESP_OK) {
    ESP_LOGI(TAG, "load_capture: no NVS namespace yet (%s) - nothing saved.", esp_err_to_name(err));
    return false;
  }

  size_t mac_len = 0;
  err = nvs_get_str(handle, NVS_KEY_MAC, nullptr, &mac_len);
  if (err != ESP_OK || mac_len == 0) {
    ESP_LOGI(TAG, "load_capture: no saved MAC in NVS (%s).", esp_err_to_name(err));
    nvs_close(handle);
    return false;
  }
  std::string mac_buf(mac_len, '\0');
  nvs_get_str(handle, NVS_KEY_MAC, &mac_buf[0], &mac_len);
  if (!mac_buf.empty() && mac_buf.back() == '\0') mac_buf.pop_back();

  size_t payload_len = 0;
  err = nvs_get_str(handle, NVS_KEY_PAYLOAD, nullptr, &payload_len);
  if (err != ESP_OK || payload_len == 0) {
    ESP_LOGI(TAG, "load_capture: no saved payload in NVS (%s).", esp_err_to_name(err));
    nvs_close(handle);
    return false;
  }
  std::string payload_buf(payload_len, '\0');
  nvs_get_str(handle, NVS_KEY_PAYLOAD, &payload_buf[0], &payload_len);
  if (!payload_buf.empty() && payload_buf.back() == '\0') payload_buf.pop_back();

  nvs_close(handle);
  mac_str = mac_buf;
  payload_hex = payload_buf;
  ESP_LOGI(TAG, "load_capture: restored MAC='%s' (len=%d), payload len=%d", mac_str.c_str(),
           (int) mac_str.length(), (int) payload_hex.length());
  return true;
}

void clear_capture() {
  nvs_handle_t handle;
  esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "clear_capture: nvs_open failed: %s", esp_err_to_name(err));
    return;
  }
  nvs_erase_key(handle, NVS_KEY_MAC);
  nvs_erase_key(handle, NVS_KEY_PAYLOAD);
  nvs_commit(handle);
  nvs_close(handle);
  ESP_LOGI(TAG, "clear_capture: cleared saved MAC/payload from NVS.");
}

}  // namespace switch2
}  // namespace esphome
