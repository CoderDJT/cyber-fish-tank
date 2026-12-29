#pragma once

#include <cstring>
#include <cstdint>

inline constexpr unsigned wifiProfileLimit = 4;

// The first three fields and their sizes also describe the earlier single-profile NVS value.
struct Credentials {
  uint8_t ssidLength;
  uint8_t passwordLength;
  uint8_t data[32 + 63];
};
static_assert(sizeof(Credentials) == 97);

struct WifiProfiles {
  uint8_t version = 1;
  uint8_t count = 0;
  Credentials entries[wifiProfileLimit]{};
};

inline bool validCredentials(const Credentials& c) {
  return c.ssidLength && c.ssidLength <= 32 && c.passwordLength <= 63 &&
         (!c.passwordLength || c.passwordLength >= 8) &&
         !std::memchr(c.data, '\0', c.ssidLength + c.passwordLength);
}

inline bool matchesNetwork(const Credentials& entry, const uint8_t* ssid, unsigned length, bool secure) {
  return entry.ssidLength && entry.ssidLength == length && (entry.passwordLength != 0) == secure &&
         std::memcmp(entry.data, ssid, length) == 0;
}

inline int findWifiProfile(const WifiProfiles& profiles, const uint8_t* ssid, unsigned length, bool secure) {
  for (unsigned i = 0; i < profiles.count; ++i) {
    if (matchesNetwork(profiles.entries[i], ssid, length, secure)) return static_cast<int>(i);
  }
  return -1;
}

inline bool validWifiProfiles(const WifiProfiles& profiles) {
  if (profiles.version != 1 || profiles.count > wifiProfileLimit) return false;
  for (unsigned i = 0; i < profiles.count; ++i) {
    const auto& entry = profiles.entries[i];
    if (!validCredentials(entry) ||
        findWifiProfile(profiles, entry.data, entry.ssidLength, entry.passwordLength != 0) != static_cast<int>(i)) {
      return false;
    }
  }
  return true;
}

// Promote the successful profile and keep the most recently used profiles.
inline bool rememberWifiProfile(WifiProfiles& profiles, const Credentials& entry) {
  const int existing = findWifiProfile(profiles, entry.data, entry.ssidLength, entry.passwordLength != 0);
  if (existing == 0 && profiles.entries[0].passwordLength == entry.passwordLength &&
      std::memcmp(profiles.entries[0].data, entry.data, entry.ssidLength + entry.passwordLength) == 0) return false;
  unsigned target = existing < 0 ? profiles.count : static_cast<unsigned>(existing);
  if (target >= wifiProfileLimit) target = wifiProfileLimit - 1;
  if (existing < 0 && profiles.count < wifiProfileLimit) ++profiles.count;
  while (target > 0) {
    profiles.entries[target] = profiles.entries[target - 1];
    --target;
  }
  profiles.entries[0] = entry;
  return true;
}
