// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <cinttypes>

#include "demo_show.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "uniglow/version.h"

namespace {

constexpr char kTag[] = "uniglow";
constexpr uint32_t kLogEveryNthFrame = 80;  // every two seconds
constexpr uint32_t kRenderStackBytes = 8192;
constexpr UBaseType_t kRenderPriority = 15;
constexpr BaseType_t kRenderCore = 1;  // Wi-Fi will run on core 0

class EspClock : public uniglow::Clock {
 public:
  uint32_t nowMs() const override { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }
};

// There is no DMX output yet. The task computes all frames and logs the state.
// Logging here is only acceptable until this task sends real DMX frames.
void renderTask(void*) {
  static uniglow::DemoShow show;
  const EspClock clock;
  int64_t longestUs = 0;
  TickType_t wakeTime = xTaskGetTickCount();

  for (uint32_t frame = 0;; ++frame) {
    const int64_t startUs = esp_timer_get_time();
    show.update(clock.nowMs());
    longestUs = std::max(longestUs, esp_timer_get_time() - startUs);

    if (frame % kLogEveryNthFrame == 0) {
      const uint8_t* dmx = show.engine().universe().data();
      ESP_LOGI(kTag, "%s: speed %.2f, beat %" PRIu32 ", pan %u, tilt %u, longest frame %" PRId64 " us",
               show.engine().scene()->name.c_str(), static_cast<double>(show.engine().speed()),
               show.features().beatCount, static_cast<unsigned>(dmx[0]),
               static_cast<unsigned>(dmx[2]), longestUs);
      longestUs = 0;
    }
    vTaskDelayUntil(&wakeTime, pdMS_TO_TICKS(uniglow::DemoShow::kFrameMs));
  }
}

}  // namespace

extern "C" void app_main() {
  ESP_LOGI(kTag, "Uniglow %s", uniglow::version());
  if (xTaskCreatePinnedToCore(renderTask, "render", kRenderStackBytes, nullptr, kRenderPriority,
                              nullptr, kRenderCore) != pdPASS) {
    ESP_LOGE(kTag, "Could not start the render task");
  }
}
