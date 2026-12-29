#pragma once

#include <cstdint>

inline constexpr int64_t firstValidTime = 1704067200;  // 2024-01-01 UTC

// Stored separately from the playlist. Times are minutes in the clock's time zone.
struct PowerSchedule {
  uint8_t version = 1;
  uint8_t enabled = 0;
  uint16_t on = 8 * 60;
  uint16_t off = 23 * 60;
};

constexpr bool validSchedule(const PowerSchedule& s) {
  return s.version == 1 && s.enabled <= 1 && s.on < 1440 && s.off < 1440 && s.on != s.off;
}

constexpr bool screenAwake(const PowerSchedule& s, int64_t utcSeconds, int utcMinutes, bool pairing) {
  // Keep the panel accessible until the first time sync and while showing a pairing code.
  if (!s.enabled || pairing || utcSeconds < firstValidTime || !validSchedule(s)) return true;
  const int minute = (utcSeconds / 60 + utcMinutes) % 1440;
  return s.on < s.off ? minute >= s.on && minute < s.off
                      : minute >= s.on || minute < s.off;
}
