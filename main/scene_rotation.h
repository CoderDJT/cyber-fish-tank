#pragma once

#include <cstdint>

enum class DisplayMode : uint8_t { Auto, Planted, Prism, Betta, Clock, Weather };
inline constexpr uint32_t sceneDurationMs = 30000;

constexpr DisplayMode sceneAt(DisplayMode mode, uint64_t elapsedMs) {
  if (mode != DisplayMode::Auto) return mode;
  return (elapsedMs / sceneDurationMs) % 2 == 0 ? DisplayMode::Planted : DisplayMode::Betta;
}

inline constexpr unsigned maxScenes = 5;

struct SceneSlot {
  DisplayMode view;
  uint16_t seconds;
};

struct Playlist {
  uint8_t count;
  SceneSlot slots[maxScenes];
};

struct ScenePosition {
  DisplayMode view;
  uint64_t elapsedMs;
  uint64_t previousVisitsMs = 0;
};

constexpr DisplayMode nextManualScene(const Playlist& playlist, DisplayMode current) {
  if (current == DisplayMode::Auto || playlist.count == 0) return current;
  for (unsigned i = 0; i < playlist.count; ++i) {
    if (playlist.slots[i].view == current) return playlist.slots[(i + 1) % playlist.count].view;
  }
  return playlist.slots[0].view;
}

constexpr bool validPlaylist(const Playlist& playlist) {
  if (playlist.count < 1 || playlist.count > maxScenes) return false;
  uint8_t seen = 0;
  for (unsigned i = 0; i < playlist.count; ++i) {
    const auto& slot = playlist.slots[i];
    const unsigned id = static_cast<unsigned>(slot.view);
    if (id < 1 || id > maxScenes || slot.seconds < 5 || slot.seconds > 900 || (seen & (1u << id))) {
      return false;
    }
    seen |= 1u << id;
  }
  return true;
}

constexpr ScenePosition sceneAt(const Playlist& playlist, DisplayMode mode, uint64_t elapsedMs) {
  if (mode != DisplayMode::Auto) return {mode, elapsedMs};
  uint32_t cycleSeconds = 0;
  for (unsigned i = 0; i < playlist.count; ++i) cycleSeconds += playlist.slots[i].seconds;
  if (!cycleSeconds) return {DisplayMode::Planted, elapsedMs};
  const uint32_t cycleMs = cycleSeconds * 1000;
  uint64_t position = elapsedMs % cycleMs;
  for (unsigned i = 0; i < playlist.count; ++i) {
    const auto& slot = playlist.slots[i];
    const uint32_t duration = slot.seconds * 1000;
    if (position < duration) return {slot.view, position, (elapsedMs / cycleMs) * duration};
    position -= duration;
  }
  return {DisplayMode::Planted, elapsedMs};
}
