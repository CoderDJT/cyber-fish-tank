#include "sdkconfig.h"
#include "vibration.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include <cstdio>

#if CONFIG_AQUARIUM_VIBRATION_GPIO >= 0
namespace {
constexpr int pin = CONFIG_AQUARIUM_VIBRATION_GPIO;
constexpr auto input = static_cast<gpio_num_t>(pin);
static_assert(GPIO_IS_VALID_GPIO(pin), "Invalid vibration input GPIO");
static_assert(pin != CONFIG_AQUARIUM_TFT_SCLK && pin != CONFIG_AQUARIUM_TFT_MOSI &&
              pin != CONFIG_AQUARIUM_TFT_CS && pin != CONFIG_AQUARIUM_TFT_DC &&
              pin != CONFIG_AQUARIUM_TFT_RST && pin != CONFIG_AQUARIUM_TFT_BL,
              "Vibration input conflicts with the display");
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
VibrationCounter sensor;
int idle;
bool ready;

void handlePulse(void*) {
  const auto now = esp_timer_get_time();
  portENTER_CRITICAL_ISR(&lock);
  sensor.pulse(now);
  portEXIT_CRITICAL_ISR(&lock);
}

esp_err_t configureInput() {
  gpio_config_t config{};
  config.pin_bit_mask = 1ULL << pin;
  config.mode = GPIO_MODE_INPUT;
  config.pull_up_en = GPIO_PULLUP_ENABLE;
  config.intr_type = GPIO_INTR_DISABLE;
  auto result = gpio_config(&config);
  if (result != ESP_OK) return result;
  result = gpio_install_isr_service(0);
  if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) return result;
  // Different comparator boards have opposite idle levels. Count only
  // transitions away from idle so a long pulse has no second release event.
  idle = gpio_get_level(input);
  result = gpio_set_intr_type(input, idle ? GPIO_INTR_NEGEDGE : GPIO_INTR_POSEDGE);
  if (result != ESP_OK) return result;
  return gpio_isr_handler_add(input, handlePulse, nullptr);
}
}  // namespace

void startVibrationSensor() {
  const auto result = configureInput();
  ready = result == ESP_OK;
  if (ready) reportVibration(true);
  else std::printf("VIB GPIO%d setup failed: %s\n", pin, esp_err_to_name(result));
}

bool reportVibration(bool force) {
  static uint32_t reported = 0;
  if (!ready) {
    if (force) std::puts("VIB unavailable");
    return false;
  }
  portENTER_CRITICAL(&lock);
  const auto count = sensor.count;
  portEXIT_CRITICAL(&lock);
  const bool changed = reported != count;
  if (!force && !changed) return false;
  if (!force) reported = count;
  std::printf("VIB GPIO%d idle=%d level=%d count=%lu\n", pin, idle, gpio_get_level(input),
              static_cast<unsigned long>(count));
  return changed;
}
#else
void startVibrationSensor() {}
bool reportVibration(bool force) {
  if (force) std::puts("VIB disabled");
  return false;
}
#endif
