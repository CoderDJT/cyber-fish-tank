#include "sdkconfig.h"

#if CONFIG_AQUARIUM_NETWORK

#include "network_screen.h"
#include "clock_faces.h"
#include "gfx.h"
#include "weather_cities.h"

#include <LovyanGFX.hpp>
#include <cstdio>
#include <ctime>
#include <sys/time.h>

namespace {
LGFX_Sprite screen;
constexpr uint16_t aqua = 0x5FDF;
constexpr uint16_t subdued = 0xADBC;
constexpr uint16_t gold = 0xFDCB;
constexpr uint16_t border = 0x324A;

void textAt(const char* text, int x, int y, const lgfx::IFont* font, uint16_t color) {
  screen.setFont(font);
  screen.setTextColor(color);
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
    case WifiState::Connecting: return "正在连接网络";
    case WifiState::Online: return "正在同步时间";
    case WifiState::Rejected: return "请检查配网设置";
    case WifiState::Offline: return "网络已断开";
    case WifiState::Unconfigured: return "请在小程序配网";
  }
  return "网络不可用";
}

void clockScreen(const NetworkSnapshot& state, uint64_t elapsedMs) {
  timeval now{};
  gettimeofday(&now, nullptr);
  if (now.tv_sec < firstValidTime) {
    centered("等待校时", 48, &fonts::efontCN_24, aqua);
    centered("--:--", 107, &fonts::DejaVu56, TFT_WHITE);
    centered(wifiMessage(state.wifi), 172, &fonts::efontCN_16, subdued);
    return;
  }

  const std::time_t local = now.tv_sec + state.location.utcMinutes * 60;
  std::tm time{};
  gmtime_r(&local, &time);
  const auto face = static_cast<ClockFace>(state.display.face ? state.display.face : 1 + elapsedMs / 5000 % clockFaceCount);
  const float seconds = time.tm_sec + now.tv_usec * .000001f;
  drawClockFace(face, time, seconds);
  const char* days[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
  char date[32];
  std::snprintf(date, sizeof(date), "%02d/%02d  %s", time.tm_mon + 1, time.tm_mday, days[time.tm_wday]);
  if (face == ClockFace::Tide) {
    centered(date, 153, &fonts::efontCN_14, aqua);
    drawClockHands(time, seconds);
  } else if (face == ClockFace::Sunset) {
    centered(date, 23, &fonts::efontCN_16, 0xff57);
  } else if (face == ClockFace::Orbit) {
    centered(date, 65, &fonts::efontCN_16, aqua);
  }
  static unsigned seen = 0;
  const unsigned bit = 1u << unsigned(face);
  if (!(seen & bit)) {
    seen |= bit;
    std::printf("Clock face %u rendered, inset %u px\n", unsigned(face), unsigned(state.display.inset));
  }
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
  textAt("日期", 43, 120, &fonts::efontCN_16, subdued);
  textAt("天气", 107, 120, &fonts::efontCN_16, subdued);
  textAt("低温", 165, 120, &fonts::efontCN_16, aqua);
  textAt("高温", 208, 120, &fonts::efontCN_16, gold);
  const auto localNow = now + reading.utcOffsetSeconds;
  std::tm local{};
  gmtime_r(&localNow, &local);
  const int today = (local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday;

  unsigned row = 0;
  for (unsigned i = 0; i < reading.dayCount && row < forecastDays - 1; ++i) {
    const auto& day = reading.days[i];
    if (day.date <= today) continue;
    const int y = 149 + row * 31;
    if (row) screen.drawFastHLine(16, y - 16, FB_W - 32, border);
    char date[12], low[8], high[8];
    std::snprintf(date, sizeof(date), "%02ld/%02ld", static_cast<long>(day.date / 100 % 100),
                  static_cast<long>(day.date % 100));
    std::snprintf(low, sizeof(low), "%d°", day.low);
    std::snprintf(high, sizeof(high), "%d°", day.high);
    textAt(date, 43, y, &fonts::DejaVu18, TFT_WHITE);
    textAt(condition(day.code), 107, y, &fonts::efontCN_16, TFT_WHITE);
    textAt(low, 165, y, &fonts::efontCN_16, aqua);
    textAt(high, 208, y, &fonts::efontCN_16, gold);
    ++row;
  }
  if (row == 0) centered("暂无未来天气", 158, &fonts::efontCN_16, subdued);
}

void weatherIcon(uint8_t code) {
  const bool clear = code == 0;
  if (code <= 2) {
    const int x = clear ? 32 : 27, y = clear ? 29 : 24;
    screen.fillCircle(x, y, 8, gold);
    for (int d : {-1, 1}) {
      screen.fillCircle(x + 12 * d, y, 1, gold);
      screen.fillCircle(x, y + 12 * d, 1, gold);
      for (int e : {-1, 1}) screen.fillCircle(x + 9 * d, y + 9 * e, 1, gold);
    }
    if (clear) return;
  }
  const int y = code <= 3 ? 32 : 27;
  screen.fillCircle(25, y, 6, TFT_WHITE);
  screen.fillCircle(33, y - 4, 9, TFT_WHITE);
  screen.fillCircle(42, y, 6, TFT_WHITE);
  screen.fillRect(25, y, 17, 7, TFT_WHITE);
  if (code >= 95) {
    screen.fillTriangle(33, 30, 28, 38, 36, 38, gold);
    screen.fillTriangle(31, 36, 39, 36, 31, 45, gold);
  } else if (code == 45 || code == 48) {
    screen.drawFastHLine(23, 37, 20, subdued);
    screen.drawFastHLine(27, 41, 16, subdued);
  } else if (code >= 51) {
    const bool snow = (code >= 71 && code <= 77) || code == 85 || code == 86;
    for (int x : {25, 33, 41}) {
      if (snow) screen.fillCircle(x, 39, 2, TFT_WHITE);
      else lineAA(x, 36, x - 3, 42, 2, aqua, 1);
    }
  }
}

void weatherScreen(const NetworkSnapshot& state) {
  const auto city = state.location.city;
  const char* name = weatherCityNames[city < weatherCityCount ? city : 0];
  for (int y = 0; y < FB_H; ++y) {
    const int light = y < 103 ? 103 - y : 0;
    fb_hline(0, FB_W, y, rgb565(0, 12 + light / 2, 28 + light));
  }
  const auto& reading = state.weather;
  if (!reading.updated) {
    centered(name, 40, &fonts::efontCN_24, aqua);
    centered("--℃", 102, &fonts::efontCN_24, TFT_WHITE);
    centered(weatherStatus(state.wifi), 159, &fonts::efontCN_16, subdued);
    return;
  }

  const auto now = std::time(nullptr);
  weatherIcon(reading.code);
  textAt(name, 92, 29, &fonts::efontCN_24, TFT_WHITE);
  if (now - reading.updated > 1800) {
    textAt("缓存天气", 186, 29, &fonts::efontCN_16, gold);
  } else {
    const std::time_t local = now + state.location.utcMinutes * 60;
    std::tm time{};
    gmtime_r(&local, &time);
    char stamp[8];
    std::strftime(stamp, sizeof(stamp), "%H:%M", &time);
    textAt(stamp, 186, 29, &fonts::DejaVu24, aqua);
  }
  char value[18], humidity[20];
  std::snprintf(value, sizeof(value), "%.1f", reading.temperatureTenths * 0.1);
  std::snprintf(humidity, sizeof(humidity), "湿度 %u%%", static_cast<unsigned>(reading.humidity));
  screen.setFont(&fonts::DejaVu40);
  if (screen.textWidth(value) > 98) screen.setFont(&fonts::DejaVu24);
  const int width = screen.textWidth(value);
  screen.setTextColor(TFT_WHITE);
  screen.drawString(value, 64, 74);
  textAt("℃", 79 + width / 2, 69, &fonts::efontCN_24, aqua);
  const char* summary = condition(reading.code);
  screen.setFont(&fonts::efontCN_24);
  if (screen.textWidth(summary) <= 76) textAt(summary, 185, 61, &fonts::efontCN_24, gold);
  else textAt(summary, 185, 61, &fonts::efontCN_16, gold);
  textAt(humidity, 185, 87, &fonts::efontCN_16, TFT_WHITE);
  screen.drawFastHLine(15, 103, FB_W - 30, 0x2d5b);
  drawForecast(reading, now);
}
}  // namespace

void drawNetworkScreen(DisplayMode view, const NetworkSnapshot& state, uint64_t elapsedMs) {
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
    clockScreen(state, elapsedMs);
  } else {
    weatherScreen(state);
  }
}

#endif
