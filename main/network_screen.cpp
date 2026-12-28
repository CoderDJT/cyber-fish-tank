#include "sdkconfig.h"

#if CONFIG_AQUARIUM_NETWORK

#include "network_screen.h"
#include "gfx.h"
#include "weather_cities.h"

#include <LovyanGFX.hpp>
#include <cstdio>
#include <ctime>

namespace {
LGFX_Sprite screen;
constexpr uint16_t aqua = 0x5FDF;
constexpr uint16_t subdued = 0xADBC;
constexpr uint16_t gold = 0xFDCB;
constexpr uint16_t border = 0x324A;

void textAt(const char* text, int x, int y, const lgfx::IFont* font, uint16_t color) {
  screen.setFont(font);
  screen.setTextColor(color, TFT_BLACK);
  screen.drawString(text, x, y);
}

void centered(const char* text, int y, const lgfx::IFont* font, uint16_t color) {
  textAt(text, FB_W / 2, y, font, color);
}

void heading(const char* text) {
  centered(text, 33, &fonts::DejaVu24, aqua);
  screen.drawFastHLine(27, 55, FB_W - 54, border);
}

const char* wifiMessage(WifiState state) {
  switch (state) {
    case WifiState::Connecting: return "Connecting to Wi-Fi";
    case WifiState::Online: return "Waiting for data";
    case WifiState::Rejected: return "Check Wi-Fi settings";
    case WifiState::Offline: return "Wi-Fi offline";
    case WifiState::Unconfigured: return "Set up Wi-Fi in app";
  }
  return "Wi-Fi unavailable";
}

void clockScreen(const NetworkSnapshot& state) {
  heading("CLOCK");
  const auto now = std::time(nullptr);
  if (now < 1704067200) {
    centered("--:--", 107, &fonts::DejaVu56, TFT_WHITE);
    centered(wifiMessage(state.wifi), 172, &fonts::DejaVu18, subdued);
    return;
  }

  const auto local = now + state.location.utcMinutes * 60;
  std::tm time{};
  gmtime_r(&local, &time);
  char timeText[8], date[20], seconds[8];
  std::strftime(timeText, sizeof(timeText), "%H:%M", &time);
  std::strftime(date, sizeof(date), "%Y-%m-%d", &time);
  std::strftime(seconds, sizeof(seconds), "%S", &time);
  centered(timeText, 106, &fonts::DejaVu56, TFT_WHITE);
  centered(seconds, 147, &fonts::DejaVu18, aqua);
  centered(date, 191, &fonts::DejaVu24, subdued);
}

const char* condition(uint8_t code) {
  switch (code) {
    case 0: return "晴";
    case 1: case 2: return "多云";
    case 3: return "阴";
    case 45: case 48: return "雾";
    case 51: case 53: case 55: return "毛毛雨";
    case 56: case 57: case 66: case 67: return "冻雨";
    case 61: return "小雨";
    case 63: return "中雨";
    case 65: return "大雨";
    case 71: return "小雪";
    case 73: return "中雪";
    case 75: return "大雪";
    case 77: return "雪粒";
    case 80: case 81: case 82: return "阵雨";
    case 85: case 86: return "阵雪";
    case 95: return "雷雨";
    case 96: case 99: return "雷暴冰雹";
    default: return "未知";
  }
}

const char* weatherStatus(WifiState state) {
  switch (state) {
    case WifiState::Connecting: return "正在连接网络";
    case WifiState::Online: return "正在获取天气";
    case WifiState::Rejected: return "请检查配网设置";
    case WifiState::Offline: return "网络已断开";
    case WifiState::Unconfigured: return "请在小程序配网";
  }
  return "天气暂不可用";
}

void drawForecast(const WeatherReading& reading, std::time_t now) {
  textAt("日期", 46, 112, &fonts::efontCN_14, subdued);
  textAt("天气", 116, 112, &fonts::efontCN_14, subdued);
  textAt("低温 / 高温", 190, 112, &fonts::efontCN_14, subdued);
  const auto localNow = now + reading.utcOffsetSeconds;
  std::tm local{};
  gmtime_r(&localNow, &local);
  const int today = (local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday;

  unsigned row = 0;
  for (unsigned i = 0; i < reading.dayCount && row < forecastDays - 1; ++i) {
    const auto& day = reading.days[i];
    if (day.date <= today) continue;
    const int y = 135 + row * 26;
    char date[12], range[24];
    std::snprintf(date, sizeof(date), "%02ld/%02ld", static_cast<long>(day.date / 100 % 100),
                  static_cast<long>(day.date % 100));
    std::snprintf(range, sizeof(range), "%d°/%d°", day.low, day.high);
    textAt(date, 46, y, &fonts::DejaVu18, TFT_WHITE);
    textAt(condition(day.code), 116, y, &fonts::efontCN_16, aqua);
    textAt(range, 190, y, &fonts::efontCN_16, TFT_WHITE);
    ++row;
  }
  if (row == 0) centered("暂无未来天气", 158, &fonts::efontCN_16, subdued);
}

void weatherScreen(const NetworkSnapshot& state) {
  const auto city = state.location.city;
  char title[36];
  std::snprintf(title, sizeof(title), "%s天气", weatherCityNames[city < weatherCityCount ? city : 0]);
  centered(title, 28, &fonts::efontCN_24, aqua);
  screen.drawFastHLine(20, 46, FB_W - 40, border);
  const auto& reading = state.weather;
  if (!reading.updated) {
    centered("--℃", 102, &fonts::efontCN_24, TFT_WHITE);
    centered(weatherStatus(state.wifi), 159, &fonts::efontCN_16, subdued);
    return;
  }

  const auto now = std::time(nullptr);
  char value[18], humidity[20];
  std::snprintf(value, sizeof(value), "%.1f℃", reading.temperatureTenths * 0.1);
  std::snprintf(humidity, sizeof(humidity), "湿度 %u%%", static_cast<unsigned>(reading.humidity));
  textAt(value, 78, 73, &fonts::efontCN_24, TFT_WHITE);
  textAt(condition(reading.code), 176, 64, &fonts::efontCN_16, gold);
  textAt(humidity, 176, 84, &fonts::efontCN_14, subdued);
  screen.drawFastHLine(20, 99, FB_W - 40, border);
  drawForecast(reading, now);
  if (now - reading.updated > 1800) {
    centered("缓存天气", 215, &fonts::efontCN_14, subdued);
  }
}
}  // namespace

void drawNetworkScreen(DisplayMode view, const NetworkSnapshot& state) {
  static bool ready = false;
  if (!ready) {
    screen.setColorDepth(16);
    screen.setBuffer(FB, FB_W, FB_H, 16);
    screen.setTextDatum(middle_center);
    ready = true;
  }
  if (state.pairingCode >= 0) {
    heading("BLUETOOTH");
    char pin[8];
    std::snprintf(pin, sizeof(pin), "%06lu", static_cast<unsigned long>(state.pairingCode));
    centered(pin, 111, &fonts::DejaVu40, TFT_WHITE);
    centered("Enter on your phone", 174, &fonts::DejaVu18, subdued);
  } else if (view == DisplayMode::Clock) {
    clockScreen(state);
  } else {
    weatherScreen(state);
  }
}

#endif
