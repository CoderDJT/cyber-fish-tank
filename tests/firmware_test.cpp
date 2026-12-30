// Host tests for the portable firmware logic. Build with C++17 and assertions enabled.
#include "../main/scene_rotation.h"
#include "../main/wifi_profiles.h"
#include "../main/power_schedule.h"
#include "../main/vibration.h"

#include <cassert>

constexpr Playlist playlist{2, {{DisplayMode::Clock, 15}, {DisplayMode::Betta, 30}}};
static_assert(validPlaylist(playlist));
constexpr auto nextClock = sceneAt(playlist, DisplayMode::Auto, 45000);
static_assert(nextClock.view == DisplayMode::Clock && nextClock.previousVisitsMs == 15000);
constexpr auto nextBetta = sceneAt(playlist, DisplayMode::Auto, 60000);
static_assert(nextBetta.view == DisplayMode::Betta && nextBetta.elapsedMs == 0);
static_assert(sceneAt(playlist, DisplayMode::Clock, 45000).previousVisitsMs == 0);
static_assert(nextManualScene(playlist, DisplayMode::Auto) == DisplayMode::Auto);
static_assert(nextManualScene(playlist, DisplayMode::Clock) == DisplayMode::Betta);
static_assert(nextManualScene(playlist, DisplayMode::Betta) == DisplayMode::Clock);
static_assert(nextManualScene(playlist, DisplayMode::Prism) == DisplayMode::Clock);
constexpr Playlist oneScene{1, {{DisplayMode::Clock, 15}}};
static_assert(nextManualScene(oneScene, DisplayMode::Clock) == DisplayMode::Clock);
static_assert(nextManualScene(Playlist{}, DisplayMode::Betta) == DisplayMode::Betta);

constexpr PowerSchedule day{1, 1, 480, 1380};
constexpr PowerSchedule night{1, 1, 1320, 360};
constexpr auto midnight = firstValidTime + 86400;
static_assert(!validSchedule({1, 1, 10, 10}));
static_assert(!validSchedule({1, 1, 0, 1440}));
static_assert(!validSchedule({1, 2, 0, 120}));
static_assert(screenAwake({}, midnight, 0, false));
static_assert(screenAwake(day, 0, 0, false));
static_assert(screenAwake(day, midnight, 0, true));
static_assert(!screenAwake(day, midnight - 1, 480, false));
static_assert(screenAwake(day, midnight, 480, false));
static_assert(!screenAwake(day, midnight + 15 * 3600, 480, false));
static_assert(screenAwake(night, midnight, -120, false));
static_assert(screenAwake(night, midnight, 0, false));
static_assert(!screenAwake(night, midnight + 6 * 3600, 0, false));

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
  VibrationCounter sensor;
  // One tap followed by two more signals from the same vibration.
  sensor.pulse(0);
  sensor.pulse(200000);
  sensor.pulse(1300000);
  sensor.pulse(2799999);
  assert(sensor.count == 1);
  sensor.pulse(4299999);
  sensor.pulse(5000000000LL);
  assert(sensor.count == 3);

  VibrationCounter spaced;
  spaced.pulse(0);
  spaced.pulse(600000);
  spaced.pulse(2100000);
  spaced.pulse(4000000);
  assert(spaced.count == 3);
  for (int minute = 0; minute < 1440; ++minute) {
    const auto utc = midnight + minute * 60;
    assert(screenAwake(day, utc, 0, false) == (minute >= 480 && minute < 1380));
    assert(screenAwake(night, utc, 0, false) == (minute >= 1320 || minute < 360));
  }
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
