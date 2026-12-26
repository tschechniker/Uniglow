// SPDX-License-Identifier: GPL-3.0-or-later
#include "esp_log.h"
#include "uniglow/version.h"

extern "C" void app_main() { ESP_LOGI("uniglow", "Uniglow %s", uniglow::version()); }
