#pragma once

#include <cstdint>

enum class DisplayMode { Auto, Planted, Prism, Betta };
inline constexpr uint32_t sceneDurationMs = 30000;

constexpr DisplayMode sceneAt(DisplayMode mode, uint64_t elapsedMs) {
  if (mode != DisplayMode::Auto) return mode;
  return (elapsedMs / sceneDurationMs) % 2 == 0 ? DisplayMode::Planted : DisplayMode::Betta;
}
