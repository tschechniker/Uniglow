// SPDX-License-Identifier: GPL-3.0-or-later
#include <atomic>
#include <cinttypes>
#include <csignal>
#include <string>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "platform/esp32/access_point.h"
#include "platform/esp32/dmx_output.h"
#include "platform/esp32/esp_clock.h"
#include "platform/esp32/nvs_storage.h"
#include "platform/esp32/selftest/dmx_selftest.h"
#include "platform/sockets/dns_responder.h"
#include "platform/sockets/web_files.h"
#include "platform/sockets/web_server.h"
#include "uniglow/controller.h"
#include "uniglow/version.h"

#if !defined(CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY) || !defined(CONFIG_SPIRAM_XIP_FROM_PSRAM)
#error "Uniglow needs PSRAM. Delete the outdated sdkconfig.<environment> and build again."
#endif

namespace {

constexpr char kTag[] = "uniglow";

// Rendering has core 1 for itself. Wi-Fi, lwIP and the web server use core 0,
// where the server has the lowest priority of the three.
constexpr BaseType_t kRenderCore = 1;
constexpr UBaseType_t kRenderPriority = 15;
constexpr uint32_t kRenderStackBytes = 8192;
constexpr uint32_t kFrameMs = 25;  // 40 frames per second
constexpr uint32_t kLiveSaveQuietMs = 10000;  // spares the flash
constexpr BaseType_t kServerCore = 0;
constexpr UBaseType_t kServerPriority = 5;
constexpr UBaseType_t kMonitorPriority = 1;
constexpr uint32_t kMonitorStackBytes = 3072;
constexpr uint32_t kMonitorIntervalMs = 10000;

// Matches the available memory and CONFIG_LWIP_MAX_SOCKETS: three browsers
// with live view and DMX monitor.
constexpr uniglow::ServerLimits kServerLimits{12, 6, 2048, 1, true};

const uniglow::EspClock espClock;

std::atomic<uint32_t> longestFrameUs{0};
std::atomic<uint32_t> longestDelayUs{0};  // of the start of a frame
std::atomic<uint32_t> lateFrames{0};

uniglow::Controller& controller() {
  // Too large for the internal memory, which Wi-Fi, stacks and DMA need.
  EXT_RAM_BSS_ATTR static uniglow::Controller instance;
  return instance;
}

#ifdef UNIGLOW_DMX_SELFTEST
uniglow::EspDmxOutput dmxOutput;

void testTask(void*) {
  if (!dmxOutput.start(xTaskGetCurrentTaskHandle())) ESP_LOGE(kTag, "No DMX output");
  uniglow::selftest::sendTestImages(dmxOutput, UINT32_MAX);
}
#endif

// There is no DMX output yet, so the frames are only shown in the browser.
void renderTask(void*) {
  controller().renderFrame(espClock.nowMs());
  ESP_LOGI(kTag, "First frame %" PRIu32 " ms after the start", esp_log_timestamp());
  TickType_t wakeTime = xTaskGetTickCount();
  vTaskDelayUntil(&wakeTime, pdMS_TO_TICKS(kFrameMs));
  int64_t expected = esp_timer_get_time();
  for (;;) {
    const int64_t start = esp_timer_get_time();
    if (start - expected > longestDelayUs) longestDelayUs = static_cast<uint32_t>(start - expected);
    expected = start + kFrameMs * 1000;
    controller().renderFrame(espClock.nowMs());
    const auto duration = static_cast<uint32_t>(esp_timer_get_time() - start);
    if (duration > longestFrameUs) longestFrameUs = duration;
    // Returns false if the next frame should have started already.
    if (xTaskDelayUntil(&wakeTime, pdMS_TO_TICKS(kFrameMs)) == pdFALSE) ++lateFrames;
  }
}

// Logs how much memory and time are left.
void monitorTask(void*) {
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(kMonitorIntervalMs));
    constexpr uint32_t kCaps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    ESP_LOGI(kTag,
             "heap: %u free, %u lowest, %u largest block; PSRAM: %u free; frames: longest %" PRIu32
             " us, longest delay %" PRIu32 " us, %" PRIu32 " late",
             static_cast<unsigned>(heap_caps_get_free_size(kCaps)),
             static_cast<unsigned>(heap_caps_get_minimum_free_size(kCaps)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(kCaps)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
             longestFrameUs.load(), longestDelayUs.load(), lateFrames.load());
  }
}

// Before the light starts, so that it continues with the last scene. Without a
// storage, the sample show runs and the web interface says that nothing is saved.
void loadShow() {
  static uniglow::NvsStorage storage;
  if (!storage.open()) {
    controller().setStorageUnreadable();
  } else if (!controller().open(storage, {0, kLiveSaveQuietMs})) {
    ESP_LOGE(kTag, "The show cannot be loaded, nothing will be saved");
  }
}

// For Wi-Fi. The show has its own partition.
bool openRadioSettings() {
  esp_err_t error = nvs_flash_init();
  if (error == ESP_ERR_NVS_NO_FREE_PAGES || error == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_LOGW(kTag, "The settings are damaged and will be reset");
    error = nvs_flash_erase();
    if (error == ESP_OK) error = nvs_flash_init();
  }
  if (error != ESP_OK) ESP_LOGE(kTag, "No settings: %s", esp_err_to_name(error));
  return error == ESP_OK;
}

[[noreturn]] void serverTask() {
  static const uniglow::WebFiles files;
  EXT_RAM_BSS_ATTR static uniglow::WebServer server(controller(), files, espClock, kServerLimits);
  static uniglow::HostPolicy hosts(80, false);
  static const volatile std::sig_atomic_t never = 0;
  static uniglow::DnsResponder dns;
  if (dns.open(uniglow::AccessPoint::kAddress, 53)) {
    server.setDns(&dns);
  } else {
    ESP_LOGE(kTag, "No DNS, the name uniglow does not work");
  }
  std::string problem;
  if (!hosts.allow(uniglow::AccessPoint::kAddress) || !hosts.allow("uniglow") ||
      !server.open(uniglow::AccessPoint::kAddress, 80, problem)) {
    ESP_LOGE(kTag, "No web server: %s", problem.c_str());
  } else {
    server.setHostPolicy(hosts);
    server.run(never);
    ESP_LOGE(kTag, "The web server has stopped");
  }
  for (;;) vTaskDelay(portMAX_DELAY);  // the light continues
}

}  // namespace

// Becomes the server task, which saves a stack.
extern "C" void app_main() {
  uniglow::EspDmxOutput::holdLine();
  ESP_LOGI(kTag, "Uniglow %s", uniglow::version());
#ifdef UNIGLOW_DMX_SELFTEST
  if (uniglow::selftest::start(dmxOutput)) {
    xTaskCreatePinnedToCore(testTask, "test", kRenderStackBytes, nullptr, kRenderPriority, nullptr,
                            kRenderCore);
  }
  return;
#endif
  loadShow();
  // The light must not depend on anything that follows.
  if (xTaskCreatePinnedToCore(renderTask, "render", kRenderStackBytes, nullptr, kRenderPriority,
                              nullptr, kRenderCore) != pdPASS ||
      xTaskCreatePinnedToCore(monitorTask, "monitor", kMonitorStackBytes, nullptr,
                              kMonitorPriority, nullptr, kServerCore) != pdPASS) {
    ESP_LOGE(kTag, "Not enough memory for the tasks");
  }
  openRadioSettings();  // the radio calibration
  static uniglow::AccessPoint accessPoint;
  if (!accessPoint.start()) ESP_LOGE(kTag, "No Wi-Fi");
  vTaskPrioritySet(nullptr, kServerPriority);
  serverTask();
}
