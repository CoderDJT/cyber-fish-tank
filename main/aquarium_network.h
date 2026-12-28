#pragma once

#include "scene_rotation.h"
#include "weather_forecast.h"
#include <cstdint>

enum class WifiState : uint8_t { Unconfigured, Connecting, Online, Rejected, Offline };

struct WeatherLocation {
  int32_t latitudeE4;
  int32_t longitudeE4;
  int16_t utcMinutes;
  uint8_t city;
};

struct NetworkSnapshot {
  Playlist playlist;
  WeatherLocation location;
  WeatherReading weather;
  WifiState wifi;
  uint32_t playlistRevision;
  uint32_t viewRevision;
  DisplayMode requestedView;
  int32_t pairingCode;
};

void startAquariumNetwork();
NetworkSnapshot aquariumNetworkSnapshot();
bool requestAquariumWifiScan();
