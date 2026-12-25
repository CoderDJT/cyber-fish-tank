#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>

#include "esp_attr.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

inline uint32_t micros() {
  return static_cast<uint32_t>(esp_timer_get_time());
}

inline uint32_t millis() {
  return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}
