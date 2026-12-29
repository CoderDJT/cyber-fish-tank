// Host tests for the portable firmware logic. Build with C++17 and assertions enabled.
#include "../main/scene_rotation.h"
#include "../main/wifi_profiles.h"

#include <cassert>

constexpr Playlist playlist{2, {{DisplayMode::Clock, 15}, {DisplayMode::Betta, 30}}};
static_assert(validPlaylist(playlist));
constexpr auto nextClock = sceneAt(playlist, DisplayMode::Auto, 45000);
static_assert(nextClock.view == DisplayMode::Clock && nextClock.previousVisitsMs == 15000);
constexpr auto nextBetta = sceneAt(playlist, DisplayMode::Auto, 60000);
static_assert(nextBetta.view == DisplayMode::Betta && nextBetta.elapsedMs == 0);
static_assert(sceneAt(playlist, DisplayMode::Clock, 45000).previousVisitsMs == 0);

Credentials profile(uint8_t id, bool secure = true) {
  Credentials entry{};
  entry.ssidLength = 1;
  entry.data[0] = id;
  if (secure) {
    entry.passwordLength = 8;
    std::memset(entry.data + 1, 'x', entry.passwordLength);
  }
  assert(validCredentials(entry));
  return entry;
}

int main() {
  WifiProfiles profiles{};
  for (int i = 0; i < 4; ++i) assert(rememberWifiProfile(profiles, profile('A' + i)));
  auto first = profile('A');
  assert(rememberWifiProfile(profiles, first));
  assert(!rememberWifiProfile(profiles, first));
  first.data[1] = 'y';
  assert(rememberWifiProfile(profiles, first));
  assert(rememberWifiProfile(profiles, profile('A', false)));
  assert(profiles.count == 4);
  assert(findWifiProfile(profiles, first.data, 1, false) == 0);
  assert(findWifiProfile(profiles, first.data, 1, true) == 1);
  assert(findWifiProfile(profiles, profile('B').data, 1, true) == -1);
  assert(validWifiProfiles(profiles));
  profiles.entries[3] = profiles.entries[0];
  assert(!validWifiProfiles(profiles));
}
