// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

static inline void ignoreLog(const char*, const char*, ...) {}

#define ESP_LOGE(...) ignoreLog(__VA_ARGS__)
#define ESP_LOGW(...) ignoreLog(__VA_ARGS__)
#define ESP_LOGI(...) ignoreLog(__VA_ARGS__)
#define ESP_LOGD(...) ignoreLog(__VA_ARGS__)
#define ESP_LOGV(...) ignoreLog(__VA_ARGS__)
