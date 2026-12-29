#pragma once

#include <cstdint>
#include <ctime>

enum class ClockFace : uint8_t { Orbit = 1, Sunset, Tide, Glass };
inline constexpr uint8_t clockFaceCount = static_cast<uint8_t>(ClockFace::Glass);

void drawClockFace(ClockFace face, const std::tm& time, float seconds);
void drawClockHands(const std::tm& time, float seconds);
