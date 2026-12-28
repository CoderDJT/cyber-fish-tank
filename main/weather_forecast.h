#pragma once

#include <cstddef>
#include <cstdint>

inline constexpr unsigned forecastDays = 4;  // Today plus the next three days.

struct WeatherDay {
  int32_t date;  // YYYYMMDD in the forecast location's time zone.
  int8_t low;
  int8_t high;
  uint8_t code;
};

struct WeatherReading {
  int64_t updated;
  int16_t temperatureTenths;
  uint8_t humidity;
  uint8_t code;
  int32_t utcOffsetSeconds;
  uint8_t dayCount;
  WeatherDay days[forecastDays];
};

bool parseWeatherForecast(const char* body, std::size_t size, int64_t fetchedAt, WeatherReading& result);
