// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/esp32/access_point.h"

#include <algorithm>
#include <cstdio>
#include <string_view>

#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_wifi.h"

namespace uniglow {

namespace {

constexpr char kTag[] = "wifi";
constexpr uint8_t kChannel = 6;

// The same for all devices and documented in docs/esp32.md.
constexpr std::string_view kPassword = "uniglow-light";

bool succeeded(const char* step, esp_err_t error) {
  if (error == ESP_OK) return true;
  ESP_LOGE(kTag, "%s failed: %s", step, esp_err_to_name(error));
  return false;
}

}  // namespace

bool AccessPoint::start() {
  return succeeded("network", esp_netif_init()) &&
         succeeded("events", esp_event_loop_create_default()) && configureAddress() &&
         configureRadio() && succeeded("start", esp_wifi_start());
}

bool AccessPoint::configureAddress() {
  esp_netif_t* const network = esp_netif_create_default_wifi_ap();
  if (!network) return false;
  esp_netif_ip_info_t address{};
  // Without a router, phones know that this network does not lead to the
  // internet and can keep using mobile data.
  uint8_t offersRouter = 0;
  return succeeded("stop DHCP", esp_netif_dhcps_stop(network)) &&
         succeeded("address", esp_netif_str_to_ip4(kAddress, &address.ip)) &&
         succeeded("gateway", esp_netif_str_to_ip4(kAddress, &address.gw)) &&
         succeeded("netmask", esp_netif_str_to_ip4("255.255.255.0", &address.netmask)) &&
         succeeded("set address", esp_netif_set_ip_info(network, &address)) &&
         succeeded("DHCP options",
                   esp_netif_dhcps_option(network, ESP_NETIF_OP_SET,
                                          ESP_NETIF_ROUTER_SOLICITATION_ADDRESS, &offersRouter,
                                          sizeof(offersRouter))) &&
         succeeded("start DHCP", esp_netif_dhcps_start(network));
}

bool AccessPoint::configureRadio() {
  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  init.nvs_enable = 0;  // the driver must not store any settings

  uint8_t mac[6]{};
  wifi_config_t config{};
  if (!succeeded("MAC address", esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP))) return false;
  char* const ssid = reinterpret_cast<char*>(config.ap.ssid);
  const int length = std::snprintf(ssid, sizeof(config.ap.ssid), "Uniglow-%02X%02X", mac[4], mac[5]);
  config.ap.ssid_len = static_cast<uint8_t>(length);
  std::copy(kPassword.begin(), kPassword.end(), config.ap.password);
  config.ap.channel = kChannel;
  config.ap.authmode = WIFI_AUTH_WPA2_PSK;
  config.ap.pairwise_cipher = WIFI_CIPHER_TYPE_CCMP;
  config.ap.max_connection = kMaxStations;
  config.ap.beacon_interval = 100;
  config.ap.dtim_period = 1;

  if (!succeeded("driver", esp_wifi_init(&init)) ||
      !succeeded("storage", esp_wifi_set_storage(WIFI_STORAGE_RAM)) ||
      !succeeded("mode", esp_wifi_set_mode(WIFI_MODE_AP)) ||
      !succeeded("settings", esp_wifi_set_config(WIFI_IF_AP, &config)) ||
      !succeeded("bandwidth", esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW20))) {
    return false;
  }
  ESP_LOGI(kTag, "Network \"%s\" on channel %u, open http://%s", ssid,
           static_cast<unsigned>(kChannel), kAddress);
  return true;
}

}  // namespace uniglow
