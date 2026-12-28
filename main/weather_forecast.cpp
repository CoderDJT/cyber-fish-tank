#include "weather_forecast.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "cJSON.h"

namespace {
const cJSON* field(const cJSON* object, const char* name) {
  return cJSON_GetObjectItemCaseSensitive(object, name);
}

bool numberInRange(const cJSON* value, double low, double high) {
  return cJSON_IsNumber(value) && value->valuedouble >= low && value->valuedouble <= high;
}

int32_t dateCode(const cJSON* value) {
  const char* text = cJSON_GetStringValue(value);
  int year, month, day;
  if (!text || std::strlen(text) != 10 || std::sscanf(text, "%4d-%2d-%2d", &year, &month, &day) != 3 ||
      year < 2000 || year > 9999 || month < 1 || month > 12 || day < 1 || day > 31) return 0;
  return year * 10000 + month * 100 + day;
}

void parseDays(const cJSON* json, WeatherReading& reading) {
  const auto* offset = field(json, "utc_offset_seconds");
  if (!numberInRange(offset, -43200, 50400)) return;
  reading.utcOffsetSeconds = offset->valueint;

  const auto* daily = field(json, "daily");
  const auto* dates = field(daily, "time");
  const auto* lows = field(daily, "temperature_2m_min");
  const auto* highs = field(daily, "temperature_2m_max");
  const auto* codes = field(daily, "weather_code");
  if (!cJSON_IsArray(dates) || !cJSON_IsArray(lows) || !cJSON_IsArray(highs) || !cJSON_IsArray(codes)) return;

  int32_t previousDate = 0;
  for (unsigned i = 0; i < forecastDays; ++i) {
    const int32_t date = dateCode(cJSON_GetArrayItem(dates, i));
    const auto* low = cJSON_GetArrayItem(lows, i);
    const auto* high = cJSON_GetArrayItem(highs, i);
    const auto* code = cJSON_GetArrayItem(codes, i);
    if (date <= previousDate || !numberInRange(low, -100, 100) || !numberInRange(high, -100, 100) ||
        low->valuedouble > high->valuedouble || !numberInRange(code, 0, 99)) continue;
    reading.days[reading.dayCount++] = {date, static_cast<int8_t>(std::lround(low->valuedouble)),
                                       static_cast<int8_t>(std::lround(high->valuedouble)),
                                       static_cast<uint8_t>(code->valueint)};
    previousDate = date;
  }
}
}  // namespace

bool parseWeatherForecast(const char* body, std::size_t size, int64_t fetchedAt, WeatherReading& result) {
  cJSON* json = cJSON_ParseWithLength(body, size);
  const auto* current = field(json, "current");
  const auto* temperature = field(current, "temperature_2m");
  const auto* humidity = field(current, "relative_humidity_2m");
  const auto* code = field(current, "weather_code");
  const bool valid = numberInRange(temperature, -100, 100) && numberInRange(humidity, 0, 100) &&
                     numberInRange(code, 0, 99);
  if (valid) {
    WeatherReading reading{};
    reading.updated = fetchedAt;
    reading.temperatureTenths = std::lround(temperature->valuedouble * 10);
    reading.humidity = humidity->valueint;
    reading.code = code->valueint;
    parseDays(json, reading);
    result = reading;
  }
  cJSON_Delete(json);
  return valid;
}
