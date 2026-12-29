#include "sdkconfig.h"

#if CONFIG_AQUARIUM_NETWORK

#include "aquarium_network.h"
#include "clock_faces.h"
#include "weather_cities.h"
#include "wifi_profiles.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"

extern "C" {
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
void ble_store_config_init(void);
}

namespace {
constexpr char tag[] = "aq-network";
constexpr char nvsNamespace[] = "aqnet";
constexpr char profilesKey[] = "wifi_profiles";
constexpr uint8_t protocolVersion = 1;
constexpr unsigned packetLimit = 20;
constexpr unsigned maxNetworks = 16;
constexpr uint8_t noNetwork = 0xff;

enum class ScanState : uint8_t { Idle, Pending, Ready, Failed };

struct AccessPoint {
  uint8_t ssid[32];
  uint8_t length;
  int8_t rssi;
  bool secure;
};

struct ScanResults {
  ScanState state;
  uint8_t count;
  AccessPoint points[maxNetworks];
};

struct WifiRequest {
  Credentials credentials;
  bool reuse;
};

struct ConnectedNetwork {
  uint8_t ssid[32];
  uint8_t length;
  bool secure;
};

struct Settings {
  uint8_t version;
  Playlist playlist;
  WeatherLocation location;
  DisplayMode mode;
};

constexpr Settings initialSettings {
  1,
  {4, {{DisplayMode::Planted, 30}, {DisplayMode::Betta, 30},
       {DisplayMode::Clock, 15}, {DisplayMode::Weather, 15}, {}}},
  {399042, 1164074, 480, 1},
  DisplayMode::Auto,
};

NetworkSnapshot state {initialSettings.playlist, initialSettings.location, {},
                       WifiState::Unconfigured, 0, 0, DisplayMode::Auto, -1, {0, 2}};

bool validDisplay(DisplaySettings value) {
  return value.face <= clockFaceCount && value.inset <= 10;
}
portMUX_TYPE stateLock = portMUX_INITIALIZER_UNLOCKED;
QueueHandle_t credentialQueue;
bool hasAddress;
bool wifiAvailable;
WifiProfiles savedWifi;
ConnectedNetwork currentWifi{};
ScanResults wifiScan{};
uint8_t scanIndex = noNetwork;
uint8_t scanOffset = 0;
bool scanWithFlags = false;
uint8_t currentWifiOffset = 0;

template <typename T>
bool loadBlob(const char* key, T& value) {
  nvs_handle_t handle;
  if (nvs_open(nvsNamespace, NVS_READONLY, &handle) != ESP_OK) return false;
  size_t size = sizeof(value);
  const auto result = nvs_get_blob(handle, key, &value, &size);
  nvs_close(handle);
  return result == ESP_OK && size == sizeof(value);
}

template <typename T>
bool saveBlob(const char* key, const T& value) {
  nvs_handle_t handle;
  if (nvs_open(nvsNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
  auto result = nvs_set_blob(handle, key, &value, sizeof(value));
  if (result == ESP_OK) result = nvs_commit(handle);
  nvs_close(handle);
  return result == ESP_OK;
}

bool validLocation(const WeatherLocation& l) {
  return l.latitudeE4 >= -900000 && l.latitudeE4 <= 900000 &&
         l.longitudeE4 >= -1800000 && l.longitudeE4 <= 1800000 &&
         l.utcMinutes >= -720 && l.utcMinutes <= 840 && l.city < weatherCityCount;
}

WifiProfiles loadWifiProfiles() {
  WifiProfiles profiles{};
  if (loadBlob(profilesKey, profiles) && validWifiProfiles(profiles)) return profiles;
  profiles = {};
  Credentials previous{};
  if (loadBlob("wifi", previous) && validCredentials(previous)) {
    rememberWifiProfile(profiles, previous);
    if (!saveBlob(profilesKey, profiles)) ESP_LOGW(tag, "Could not migrate the saved Wi-Fi profile");
  }
  return profiles;
}

void setWifiState(WifiState status) {
  portENTER_CRITICAL(&stateLock);
  state.wifi = status;
  portEXIT_CRITICAL(&stateLock);
}

void setPairingCode(int32_t code) {
  portENTER_CRITICAL(&stateLock);
  state.pairingCode = code;
  portEXIT_CRITICAL(&stateLock);
}

bool connected() {
  portENTER_CRITICAL(&stateLock);
  const bool online = hasAddress;
  portEXIT_CRITICAL(&stateLock);
  return online;
}

void publishConnectedWifi(const Credentials& credentials) {
  portENTER_CRITICAL(&stateLock);
  std::memcpy(currentWifi.ssid, credentials.data, credentials.ssidLength);
  currentWifi.length = credentials.ssidLength;
  currentWifi.secure = credentials.passwordLength != 0;
  portEXIT_CRITICAL(&stateLock);
}

void wifiEvent(void*, esp_event_base_t base, int32_t event, void*) {
  if ((base == IP_EVENT && (event == IP_EVENT_STA_GOT_IP || event == IP_EVENT_STA_LOST_IP)) ||
      (base == WIFI_EVENT && event == WIFI_EVENT_STA_DISCONNECTED)) {
    portENTER_CRITICAL(&stateLock);
    hasAddress = base == IP_EVENT && event == IP_EVENT_STA_GOT_IP;
    if (!hasAddress) currentWifi = {};
    portEXIT_CRITICAL(&stateLock);
  }
}

bool initWifi() {
  if (esp_netif_init() != ESP_OK || esp_event_loop_create_default() != ESP_OK ||
      !esp_netif_create_default_wifi_sta()) return false;
  wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
  if (esp_wifi_init(&config) != ESP_OK || esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK ||
      esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, wifiEvent, nullptr) != ESP_OK ||
      esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifiEvent, nullptr) != ESP_OK ||
      esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, wifiEvent, nullptr) != ESP_OK ||
      esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK || esp_wifi_start() != ESP_OK) return false;

  esp_sntp_config_t clockConfig = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(
      2, ESP_SNTP_SERVER_LIST("ntp.aliyun.com", "pool.ntp.org"));
  clockConfig.start = false;
  const auto result = esp_netif_sntp_init(&clockConfig);
  if (result != ESP_OK) ESP_LOGW(tag, "Could not initialise SNTP: %s", esp_err_to_name(result));
  return true;
}

void stopWifiConnection() {
  esp_wifi_disconnect();
  portENTER_CRITICAL(&stateLock);
  hasAddress = false;
  currentWifi = {};
  portEXIT_CRITICAL(&stateLock);
}

bool connectWifi(const Credentials& credentials) {
  if (!validCredentials(credentials)) return false;
  wifi_config_t config{};
  std::memcpy(config.sta.ssid, credentials.data, credentials.ssidLength);
  std::memcpy(config.sta.password, credentials.data + credentials.ssidLength, credentials.passwordLength);
  return esp_wifi_set_config(WIFI_IF_STA, &config) == ESP_OK && esp_wifi_connect() == ESP_OK;
}

bool usingNetwork(const Credentials& credentials) {
  wifi_ap_record_t accessPoint{};
  return esp_wifi_sta_get_ap_info(&accessPoint) == ESP_OK &&
         matchesNetwork(credentials, accessPoint.ssid, strnlen(reinterpret_cast<const char*>(accessPoint.ssid),
                        sizeof(accessPoint.ssid)), accessPoint.authmode != WIFI_AUTH_OPEN);
}

bool getWeather(const WeatherLocation& location, WeatherReading& result) {
  char url[320];
  std::snprintf(url, sizeof(url),
                "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
                "&current=temperature_2m,relative_humidity_2m,weather_code"
                "&daily=weather_code,temperature_2m_min,temperature_2m_max&timezone=auto&forecast_days=4",
                location.latitudeE4 / 10000.0, location.longitudeE4 / 10000.0);
  esp_http_client_config_t config{};
  config.url = url;
  config.timeout_ms = 5000;
  config.crt_bundle_attach = esp_crt_bundle_attach;
  config.disable_auto_redirect = true;
  esp_http_client_handle_t client = esp_http_client_init(&config);
  if (!client) return false;
  char body[1536];
  int size = 0;
  if (esp_http_client_open(client, 0) == ESP_OK && esp_http_client_fetch_headers(client) >= 0 &&
      esp_http_client_get_status_code(client) == 200) {
    size = esp_http_client_read_response(client, body, sizeof(body));
  }
  const bool complete = esp_http_client_is_complete_data_received(client);
  esp_http_client_cleanup(client);
  if (size <= 0 || !complete) return false;

  return parseWeatherForecast(body, size, std::time(nullptr), result);
}

bool sameCoordinates(const WeatherLocation& a, const WeatherLocation& b) {
  return a.latitudeE4 == b.latitudeE4 && a.longitudeE4 == b.longitudeE4;
}

bool scanPending() {
  portENTER_CRITICAL(&stateLock);
  const bool pending = wifiScan.state == ScanState::Pending;
  portEXIT_CRITICAL(&stateLock);
  return pending;
}

esp_err_t scanAccessPoints(ScanResults& results) {
  // Use the station radio so the results match what the ESP32-S3 can join.
  const auto result = esp_wifi_scan_start(nullptr, true);
  if (result != ESP_OK) return result;
  wifi_ap_record_t ap{};
  // The driver returns the strongest APs first. Collapse repeat SSIDs from mesh nodes.
  while (results.count < maxNetworks && esp_wifi_scan_get_ap_record(&ap) == ESP_OK) {
    const auto length = strnlen(reinterpret_cast<const char*>(ap.ssid), sizeof(ap.ssid));
    if (!length || length > sizeof(AccessPoint::ssid)) continue;
    const bool secure = ap.authmode != WIFI_AUTH_OPEN;
    const auto existing = std::find_if(results.points, results.points + results.count, [&](const AccessPoint& point) {
      return secure == point.secure && length == point.length && std::memcmp(ap.ssid, point.ssid, length) == 0;
    });
    if (existing != results.points + results.count) continue;
    auto& point = results.points[results.count++];
    std::memcpy(point.ssid, ap.ssid, length);
    point.length = length;
    point.rssi = ap.rssi;
    point.secure = secure;
  }
  esp_wifi_clear_ap_list();
  return ESP_OK;
}

void wifiTask(void*) {
  WifiProfiles profiles = savedWifi;
  Credentials target{};
  unsigned nextProfile = 0;
  int64_t nextAuto = 0;
  int64_t attemptEnds = 0;
  int64_t nextWeather = 0;
  int64_t nextScan = 0;
  unsigned scanRetries = 0;
  WeatherLocation lastLocation{};
  bool online = false;
  bool manual = false;
  bool rejected = false;
  for (;;) {
    WifiRequest request{};
    const bool submitted = xQueueReceive(credentialQueue, &request, pdMS_TO_TICKS(250)) == pdTRUE;
    const int64_t seconds = esp_timer_get_time() / 1000000;

    if (submitted && !(request.reuse && online && connected() && usingNetwork(request.credentials))) {
      stopWifiConnection();
      target = request.credentials;
      attemptEnds = seconds + (connectWifi(target) ? 24 : 1);
      manual = true;
      rejected = false;
      online = false;
      nextProfile = 0;
    } else if (online && !connected()) {
      online = false;
      nextAuto = seconds;
      nextProfile = 0;
    }

    if (attemptEnds && connected() && usingNetwork(target)) {
      online = true;
      manual = false;
      rejected = false;
      attemptEnds = 0;
      nextProfile = 0;
      auto updated = profiles;
      if (rememberWifiProfile(updated, target)) {
        if (saveBlob(profilesKey, updated)) {
          profiles = updated;
          portENTER_CRITICAL(&stateLock);
          savedWifi = profiles;
          portEXIT_CRITICAL(&stateLock);
        } else {
          ESP_LOGW(tag, "Wi-Fi profile could not be saved");
        }
      }
      publishConnectedWifi(target);
      ESP_LOGI(tag, "Wi-Fi connected; %u saved profile(s)", profiles.count);
      esp_netif_sntp_start();
      nextWeather = 0;
    } else if (attemptEnds && seconds >= attemptEnds) {
      stopWifiConnection();
      attemptEnds = 0;
      if (manual) {
        rejected = true;
        nextAuto = seconds + 4;
      } else if (nextProfile >= profiles.count) {
        nextProfile = 0;
        nextAuto = seconds + 5;
      }
      manual = false;
    }

    const bool scanning = scanPending() && !attemptEnds;
    setWifiState(online ? WifiState::Online : rejected ? WifiState::Rejected :
                 attemptEnds ? WifiState::Connecting : profiles.count ? WifiState::Offline : WifiState::Unconfigured);
    if (scanning && seconds >= nextScan) {
      ScanResults results{};
      const auto result = scanAccessPoints(results);
      if (result == ESP_ERR_WIFI_STATE && scanRetries < 8) {
        ++scanRetries;
        nextScan = seconds + 1;
      } else {
        results.state = result == ESP_OK ? ScanState::Ready : ScanState::Failed;
        portENTER_CRITICAL(&stateLock);
        wifiScan = results;
        portEXIT_CRITICAL(&stateLock);
        scanRetries = 0;
        nextScan = 0;
        if (result == ESP_OK) ESP_LOGI(tag, "Wi-Fi scan complete: %u networks", results.count);
        else ESP_LOGW(tag, "Wi-Fi scan failed: %s", esp_err_to_name(result));
      }
      continue;
    }

    if (!scanning && !online && !attemptEnds && profiles.count && seconds >= nextAuto) {
      // Each call lets the station finish scanning, authenticating and obtaining DHCP.
      // Try other saved SSIDs only after this attempt finishes or times out.
      rejected = false;
      target = profiles.entries[nextProfile++];
      attemptEnds = seconds + (connectWifi(target) ? 16 : 1);
    }

    const auto location = aquariumNetworkSnapshot().location;
    if (!online || std::time(nullptr) < firstValidTime) continue;
    if (seconds < nextWeather && sameCoordinates(location, lastLocation)) continue;
    lastLocation = location;
    WeatherReading reading{};
    if (getWeather(location, reading)) {
      portENTER_CRITICAL(&stateLock);
      if (sameCoordinates(state.location, location)) state.weather = reading;
      portEXIT_CRITICAL(&stateLock);
      nextWeather = seconds + 600;
    } else {
      nextWeather = seconds + 60;
    }
  }
}

// Service, commands, state, location, Wi-Fi scan, current SSID and display settings.
#define AQ_UUID(code) BLE_UUID128_INIT(0x40, 0x1a, 0xb5, 0xe2, 0x39, 0x29, 0x63, 0xa5, \
                                       0xe2, 0x47, 0x15, 0x7b, code, 0x10, 0xab, 0x7f)
const ble_uuid128_t serviceUuid = AQ_UUID(1);
const ble_uuid128_t commandUuid = AQ_UUID(2);
const ble_uuid128_t stateUuid = AQ_UUID(3);
const ble_uuid128_t locationUuid = AQ_UUID(4);
const ble_uuid128_t wifiScanUuid = AQ_UUID(5);
const ble_uuid128_t currentWifiUuid = AQ_UUID(6);
const ble_uuid128_t displayUuid = AQ_UUID(7);
const ble_uuid128_t scheduleUuid = AQ_UUID(8);
#undef AQ_UUID

enum Result : uint8_t { Ok, Invalid, SaveFailed, Unavailable, ProfileNotFound };
Result lastResult = Ok;
Credentials incoming{};
unsigned received;
uint8_t addressType;

uint32_t readLE(const uint8_t* in, unsigned bytes) {
  uint32_t value = 0;
  for (unsigned i = 0; i < bytes; ++i) value |= uint32_t(in[i]) << (8 * i);
  return value;
}

void writeLE(uint8_t* out, uint32_t value, unsigned bytes) {
  for (unsigned i = 0; i < bytes; ++i) out[i] = static_cast<uint8_t>(value >> (8 * i));
}

Result queueWifi(const Credentials& credentials, bool reuse) {
  if (!wifiAvailable) return Unavailable;
  const WifiRequest request{credentials, reuse};
  if (xQueueOverwrite(credentialQueue, &request) != pdPASS) return Unavailable;
  setWifiState(WifiState::Connecting);
  return Ok;
}

Result configure(const uint8_t* data, unsigned length) {
  const auto current = aquariumNetworkSnapshot();
  switch (data[0]) {
    case 1:  // Start a credential upload.
      incoming = {};
      received = 0;
      if (length != 3 || !data[1] || data[1] > 32 || data[2] > 63 || (data[2] && data[2] < 8)) return Invalid;
      incoming.ssidLength = data[1];
      incoming.passwordLength = data[2];
      return Ok;
    case 2:  // Append bytes at the expected offset.
      if (length < 3 || !incoming.ssidLength || received != data[1] ||
          received + length - 2 > unsigned(incoming.ssidLength + incoming.passwordLength)) {
        incoming = {};
        return Invalid;
      }
      std::memcpy(incoming.data + received, data + 2, length - 2);
      received += length - 2;
      return Ok;
    case 3: {  // Commit the credential upload to the Wi-Fi task.
      Result result = Invalid;
      if (length == 1 && received == unsigned(incoming.ssidLength + incoming.passwordLength) &&
          validCredentials(incoming)) {
        result = queueWifi(incoming, false);
      }
      incoming = {};
      received = 0;
      return result;
    }
    case 4:  // Start a scan and select the status-only response.
      if (length != 1 && (length != 2 || data[1] != 1)) return Invalid;
      scanIndex = noNetwork;
      scanOffset = 0;
      scanWithFlags = length == 2;
      return requestAquariumWifiScan() ? Ok : Unavailable;
    case 5:  // Select a network and byte offset for the next scan read.
      if (length != 3 || data[1] >= maxNetworks || data[2] >= sizeof(AccessPoint::ssid)) return Invalid;
      scanIndex = data[1];
      scanOffset = data[2];
      return Ok;
    case 6: {  // Use a saved profile matching the uploaded SSID and security type.
      Result result = Invalid;
      if (length == 2 && data[1] <= 1 && !incoming.passwordLength && received == incoming.ssidLength &&
          validCredentials(incoming)) {
        Credentials saved{};
        portENTER_CRITICAL(&stateLock);
        const int index = findWifiProfile(savedWifi, incoming.data, incoming.ssidLength, data[1] != 0);
        if (index >= 0) saved = savedWifi.entries[index];
        portEXIT_CRITICAL(&stateLock);
        result = saved.ssidLength ? queueWifi(saved, true) : ProfileNotFound;
      }
      incoming = {};
      received = 0;
      return result;
    }
    case 7:
      if (length != 2 || data[1] >= sizeof(currentWifi.ssid)) return Invalid;
      currentWifiOffset = data[1];
      return Ok;
    case 16: {  // Ordered playlist, one byte ID and two bytes duration per entry.
      if (length < 2 || data[1] > maxScenes || length != 2u + 3u * data[1]) return Invalid;
      Playlist playlist{};
      playlist.count = data[1];
      for (unsigned i = 0; i < playlist.count; ++i) {
        const auto* item = data + 2 + 3*i;
        playlist.slots[i] = {static_cast<DisplayMode>(item[0]), static_cast<uint16_t>(readLE(item + 1, 2))};
      }
      if (!validPlaylist(playlist)) return Invalid;
      if (!saveBlob("settings", Settings{1, playlist, current.location, DisplayMode::Auto})) return SaveFailed;
      portENTER_CRITICAL(&stateLock);
      state.playlist = playlist;
      state.requestedView = DisplayMode::Auto;
      ++state.playlistRevision;
      ++state.viewRevision;
      portEXIT_CRITICAL(&stateLock);
      return Ok;
    }
    case 17: {  // Show a fixed scene, or switch back to automatic mode.
      if (length != 2 || data[1] > maxScenes) return Invalid;
      const auto mode = static_cast<DisplayMode>(data[1]);
      if (!saveBlob("settings", Settings{1, current.playlist, current.location, mode})) return SaveFailed;
      portENTER_CRITICAL(&stateLock);
      state.requestedView = mode;
      ++state.viewRevision;
      portEXIT_CRITICAL(&stateLock);
      return Ok;
    }
    case 18: {  // Weather coordinates, UTC offset in minutes and preset ID.
      if (length != 12) return Invalid;
      WeatherLocation value{static_cast<int32_t>(readLE(data + 1, 4)),
                            static_cast<int32_t>(readLE(data + 5, 4)),
                            static_cast<int16_t>(readLE(data + 9, 2)), data[11]};
      if (!validLocation(value)) return Invalid;
      if (!saveBlob("settings", Settings{1, current.playlist, value, current.requestedView})) return SaveFailed;
      portENTER_CRITICAL(&stateLock);
      if (!sameCoordinates(state.location, value)) state.weather = {};
      state.location = value;
      portEXIT_CRITICAL(&stateLock);
      return Ok;
    }
    case 19: {
      if (length != 3) return Invalid;
      const DisplaySettings value{data[1], data[2]};
      if (!validDisplay(value)) return Invalid;
      if (!saveBlob("display", value)) return SaveFailed;
      portENTER_CRITICAL(&stateLock);
      state.display = value;
      portEXIT_CRITICAL(&stateLock);
      return Ok;
    }
    case 20: {
      if (length != 6) return Invalid;
      const PowerSchedule schedule{1, data[1], static_cast<uint16_t>(readLE(data + 2, 2)),
                                   static_cast<uint16_t>(readLE(data + 4, 2))};
      if (!validSchedule(schedule)) return Invalid;
      return savePowerSchedule(schedule) ? Ok : SaveFailed;
    }
    default: return Invalid;
  }
}

unsigned readScan(uint8_t* out) {
  // Header: version, state, count, index, offset. A selected AP adds length, RSSI and security.
  unsigned length = 5;
  portENTER_CRITICAL(&stateLock);
  out[1] = static_cast<uint8_t>(wifiScan.state);
  out[2] = wifiScan.count;
  out[3] = scanIndex;
  out[4] = scanOffset;
  if (wifiScan.state == ScanState::Ready && scanIndex < wifiScan.count) {
    const auto& point = wifiScan.points[scanIndex];
    if (scanOffset < point.length) {
      out[5] = point.length;
      out[6] = static_cast<uint8_t>(point.rssi);
      out[7] = point.secure;
      if (scanWithFlags) {
        if (findWifiProfile(savedWifi, point.ssid, point.length, point.secure) >= 0) out[7] |= 2;
        if (hasAddress && point.length == currentWifi.length && point.secure == currentWifi.secure &&
            std::memcmp(point.ssid, currentWifi.ssid, point.length) == 0) out[7] |= 4;
      }
      const unsigned size = std::min(packetLimit - 8, unsigned(point.length - scanOffset));
      std::memcpy(out + 8, point.ssid + scanOffset, size);
      length = 8 + size;
    }
  }
  portEXIT_CRITICAL(&stateLock);
  return length;
}

unsigned readCurrentWifi(uint8_t* out) {
  portENTER_CRITICAL(&stateLock);
  const unsigned length = hasAddress ? currentWifi.length : 0;
  out[1] = length;
  out[2] = currentWifiOffset;
  const unsigned size = currentWifiOffset < length ? std::min(packetLimit - 3, length - currentWifiOffset) : 0;
  if (size) std::memcpy(out + 3, currentWifi.ssid + currentWifiOffset, size);
  portEXIT_CRITICAL(&stateLock);
  return 3 + size;
}

int accessCharacteristic(uint16_t connection, uint16_t, ble_gatt_access_ctxt* context, void*) {
  ble_gap_conn_desc peer{};
  if (ble_gap_conn_find(connection, &peer) != 0 || !peer.sec_state.encrypted || !peer.sec_state.authenticated) {
    return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
  }

  if (context->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
    const unsigned length = OS_MBUF_PKTLEN(context->om);
    uint8_t data[packetLimit];
    if (!length || length > sizeof(data) || os_mbuf_copydata(context->om, 0, length, data) != 0) {
      return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    lastResult = configure(data, length);
    return 0;
  }

  const auto current = aquariumNetworkSnapshot();
  uint8_t out[packetLimit] = {protocolVersion};
  unsigned length;
  if (ble_uuid_cmp(context->chr->uuid, &locationUuid.u) == 0) {
    writeLE(out + 1, current.location.latitudeE4, 4);
    writeLE(out + 5, current.location.longitudeE4, 4);
    writeLE(out + 9, static_cast<uint16_t>(current.location.utcMinutes), 2);
    out[11] = current.location.city;
    out[12] = current.weather.updated != 0;
    length = 13;
  } else if (ble_uuid_cmp(context->chr->uuid, &wifiScanUuid.u) == 0) {
    length = readScan(out);
  } else if (ble_uuid_cmp(context->chr->uuid, &currentWifiUuid.u) == 0) {
    length = readCurrentWifi(out);
  } else if (ble_uuid_cmp(context->chr->uuid, &displayUuid.u) == 0) {
    out[1] = current.display.face;
    out[2] = current.display.inset;
    length = 3;
  } else if (ble_uuid_cmp(context->chr->uuid, &scheduleUuid.u) == 0) {
    out[1] = current.schedule.enabled;
    writeLE(out + 2, current.schedule.on, 2);
    writeLE(out + 4, current.schedule.off, 2);
    out[6] = std::time(nullptr) >= firstValidTime;
    length = 7;
  } else {
    out[1] = lastResult;
    out[2] = static_cast<uint8_t>(current.wifi);
    out[3] = static_cast<uint8_t>(current.requestedView);
    out[4] = current.playlist.count;
    for (unsigned i = 0; i < out[4]; ++i) {
      out[5 + 3*i] = static_cast<uint8_t>(current.playlist.slots[i].view);
      writeLE(out + 6 + 3*i, current.playlist.slots[i].seconds, 2);
    }
    length = 5 + 3 * out[4];
  }
  return os_mbuf_append(context->om, out, length) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

constexpr ble_gatt_chr_def characteristic(const ble_uuid128_t& uuid, uint16_t flags) {
  ble_gatt_chr_def result{};
  result.uuid = &uuid.u;
  result.access_cb = accessCharacteristic;
  result.flags = flags;
  return result;
}

constexpr uint16_t securedRead = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC | BLE_GATT_CHR_F_READ_AUTHEN;
constexpr uint16_t securedWrite = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC | BLE_GATT_CHR_F_WRITE_AUTHEN;
const ble_gatt_chr_def characteristics[] = {
  characteristic(commandUuid, securedWrite),
  characteristic(stateUuid, securedRead),
  characteristic(locationUuid, securedRead),
  characteristic(wifiScanUuid, securedRead),
  characteristic(currentWifiUuid, securedRead),
  characteristic(displayUuid, securedRead),
  characteristic(scheduleUuid, securedRead),
  {},
};
const ble_gatt_svc_def services[] = {
  {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &serviceUuid.u, .includes = nullptr, .characteristics = characteristics},
  {},
};

void advertise();

int gapEvent(ble_gap_event* event, void*) {
  switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
      if (event->connect.status == 0) ble_gap_security_initiate(event->connect.conn_handle);
      else advertise();
      break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
      if (event->passkey.params.action == BLE_SM_IOACT_DISP) {
        ble_sm_io pin{};
        pin.action = BLE_SM_IOACT_DISP;
        pin.passkey = esp_random() % 1000000;
        setPairingCode(pin.passkey);
        if (ble_sm_inject_io(event->passkey.conn_handle, &pin) != 0) setPairingCode(-1);
      }
      break;
    case BLE_GAP_EVENT_ENC_CHANGE:
      setPairingCode(-1);
      break;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
      // A phone may have removed its bond. A replacement must still use authenticated SC pairing.
      const auto& pairing = event->repeat_pairing;
      ble_gap_conn_desc peer{};
      if (!pairing.new_authenticated || !pairing.new_sc || !pairing.new_bonding ||
          pairing.new_key_size < pairing.cur_key_size ||
          ble_gap_conn_find(pairing.conn_handle, &peer) != 0 ||
          ble_store_util_delete_peer(&peer.peer_id_addr) != 0) {
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
      }
      return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    case BLE_GAP_EVENT_DISCONNECT:
      setPairingCode(-1);
      incoming = {};
      received = 0;
      lastResult = Ok;
      advertise();
      break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
      advertise();
      break;
  }
  return 0;
}

void advertise() {
  // Include a short name in the first packet for phones that miss the scan response.
  static constexpr char shortName[] = "CyberTk";
  ble_hs_adv_fields fields{};
  fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
  fields.uuids128 = &serviceUuid;
  fields.num_uuids128 = 1;
  fields.uuids128_is_complete = 1;
  fields.name = reinterpret_cast<const uint8_t*>(shortName);
  fields.name_len = sizeof(shortName) - 1;
  ble_hs_adv_fields response{};
  const char* name = ble_svc_gap_device_name();
  response.name = reinterpret_cast<const uint8_t*>(name);
  response.name_len = std::strlen(name);
  response.name_is_complete = 1;
  ble_gap_adv_params params{};
  params.conn_mode = BLE_GAP_CONN_MODE_UND;
  params.disc_mode = BLE_GAP_DISC_MODE_GEN;
  if (ble_gap_adv_set_fields(&fields) != 0 || ble_gap_adv_rsp_set_fields(&response) != 0 ||
      ble_gap_adv_start(addressType, nullptr, BLE_HS_FOREVER, &params, gapEvent, nullptr) != 0) {
    ESP_LOGW(tag, "Could not start BLE advertising");
  }
}

void bleSync() {
  if (ble_hs_util_ensure_addr(0) == 0 && ble_hs_id_infer_auto(0, &addressType) == 0) {
    advertise();
    ESP_LOGI(tag, "BLE configuration service ready");
    int bonds = 0;
    if (ble_store_util_count(BLE_STORE_OBJ_TYPE_PEER_SEC, &bonds) == 0) {
      ESP_LOGI(tag, "Loaded %d saved BLE bond(s)", bonds);
    }
  }
}

void bleHost(void*) {
  nimble_port_run();
  nimble_port_freertos_deinit();
}

bool initBle() {
  if (nimble_port_init() != ESP_OK) return false;
  ble_svc_gap_init();
  ble_svc_gatt_init();
  if (ble_svc_gap_device_name_set("CyberTank WiFi") != 0 || ble_gatts_count_cfg(services) != 0 ||
      ble_gatts_add_svcs(services) != 0) return false;
  ble_hs_cfg.sync_cb = bleSync;
  ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
  ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY;
  ble_hs_cfg.sm_mitm = 1;
  ble_hs_cfg.sm_sc = 1;
  ble_hs_cfg.sm_bonding = 1;
  ble_hs_cfg.sm_our_key_dist |= BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
  ble_hs_cfg.sm_their_key_dist |= BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
  ble_store_config_init();
  nimble_port_freertos_init(bleHost);
  return true;
}
}  // namespace

NetworkSnapshot aquariumNetworkSnapshot() {
  portENTER_CRITICAL(&stateLock);
  const auto value = state;
  portEXIT_CRITICAL(&stateLock);
  return value;
}

bool requestAquariumWifiScan() {
  if (!wifiAvailable) return false;
  portENTER_CRITICAL(&stateLock);
  wifiScan.state = ScanState::Pending;
  wifiScan.count = 0;
  portEXIT_CRITICAL(&stateLock);
  return true;
}

bool savePowerSchedule(const PowerSchedule& schedule) {
  if (!validSchedule(schedule) || !saveBlob("schedule", schedule)) return false;
  portENTER_CRITICAL(&stateLock);
  state.schedule = schedule;
  portEXIT_CRITICAL(&stateLock);
  return true;
}

void startAquariumNetwork() {
  PowerSchedule schedule{};
  if (loadBlob("schedule", schedule) && validSchedule(schedule)) state.schedule = schedule;
  DisplaySettings display{};
  if (loadBlob("display", display) && validDisplay(display)) state.display = display;
  Settings saved{};
  if (loadBlob("settings", saved) && saved.version == 1 && validPlaylist(saved.playlist) && validLocation(saved.location) &&
      static_cast<unsigned>(saved.mode) <= maxScenes) {
    state.playlist = saved.playlist;
    state.location = saved.location;
    state.requestedView = saved.mode;
    ++state.viewRevision;
  }
  savedWifi = loadWifiProfiles();
  ESP_LOGI(tag, "Loaded %u saved Wi-Fi profile(s)", savedWifi.count);
  credentialQueue = xQueueCreate(1, sizeof(WifiRequest));
  wifiAvailable = credentialQueue && initWifi() && xTaskCreate(wifiTask, "aq-wifi", 8192, nullptr, 3, nullptr) == pdPASS;
  if (!wifiAvailable) ESP_LOGE(tag, "Wi-Fi service unavailable");
  if (!initBle()) ESP_LOGE(tag, "BLE configuration service unavailable");
}

#endif
