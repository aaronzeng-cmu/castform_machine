#include "castform_network.h"

#include <ArduinoJson.h>
#include <atomic>
#include <HTTPClient.h>
#include <ESPmDNS.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <time.h>

#include "weather_ca.h"

namespace {
struct WifiProfile {
  const char* ssid;
  const char* password;
};
constexpr WifiProfile profiles[] = {
    {CF_WIFI_SSID, CF_WIFI_PASSWORD},
    {CF_WIFI_SSID_2, CF_WIFI_PASSWORD_2},
    {CF_WIFI_SSID_3, CF_WIFI_PASSWORD_3},
};
constexpr unsigned profileCount = sizeof(profiles) / sizeof(profiles[0]);
unsigned slot = 0;
bool fallbackActive = false;
bool retryPending = false;

// Only the first pass filters by visibility. Later retries also cover hidden networks.
bool firstPass = false;
int32_t bootChannel[profileCount] = {};

// Skip blank slots, including the original slot when only a backup is set.
unsigned nextProfile(unsigned from) {
  while (from < profileCount &&
         (!profiles[from].ssid[0] || (firstPass && !bootChannel[from]))) ++from;
  return from;
}

#if CASTFORM_PROFILE == CF_WEATHER
constexpr uint32_t kStationTimeoutMs = 30000;
int scanned = -1;
int matchedChannel[profileCount] = {};
int matchedRssi[profileCount] = {};
bool attempted = false;
bool timedOut = false;
// Event callbacks run on a separate task. Preserve the result before switching to AP.
std::atomic<bool> associated{false};
std::atomic<unsigned> disconnectReason{0};
unsigned timeoutReason = 0;
bool timeoutAssociated = false;

void diagnoseJoin(WiFiEvent_t event, WiFiEventInfo_t info) {
  if (event == ARDUINO_EVENT_WIFI_STA_CONNECTED) associated = true;
  if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    disconnectReason = info.wifi_sta_disconnected.reason;
  }
}

void scanConfiguredNetworks() {
  attempted = true;
  scanned = WiFi.scanNetworks();
  for (int i = 0; i < scanned; ++i) {
    for (unsigned j = 0; j < profileCount; ++j) {
      if (profiles[j].ssid[0] && !matchedChannel[j] && WiFi.SSID(i) == profiles[j].ssid) {
        matchedChannel[j] = WiFi.channel(i);
        matchedRssi[j] = WiFi.RSSI(i);
      }
    }
  }
  WiFi.scanDelete();
  WiFi.onEvent(diagnoseJoin);
}
#else
constexpr uint32_t kStationTimeoutMs = 15000;
#endif
constexpr uint32_t kRetryMinMs = 30000;
constexpr uint32_t kRetryMaxMs = 300000;
constexpr uint32_t kPollMs = 15 * 60 * 1000;
constexpr time_t kEarliestTime = 1704067200;  // 2024-01-01 UTC

enum class Network { Off, Scanning, Joining, LocalAp, Station };
Network network = Network::Off;
bool stationJoined = false;
uint32_t joinDeadline = 0;
uint32_t nextReconnect = 0;
uint32_t reconnectMs = kRetryMinMs;
char apName[24] = "";

struct Reading {
  uint32_t time;
  int code;
};
constexpr double kLatitude = CF_LATITUDE;
constexpr double kLongitude = CF_LONGITUDE;
static_assert(kLatitude >= -90 && kLatitude <= 90 && kLongitude >= -180 && kLongitude <= 180,
              "Invalid weather coordinates");
constexpr int32_t kLatitudeE6 = static_cast<int32_t>(kLatitude * 1000000);
constexpr int32_t kLongitudeE6 = static_cast<int32_t>(kLongitude * 1000000);
struct CachedReading {
  int32_t latitude;
  int32_t longitude;
  Reading reading;
};
struct WeatherResult {
  uint32_t generation;
  Reading reading;
};
Preferences weatherStore;
bool cacheReady = false;
Reading lastReading{0, -1};
QueueHandle_t weatherResults = nullptr;
bool requestInFlight = false;
bool fresh = false;
bool forcedOffline = false;
uint32_t generation = 0;
uint32_t nextFetch = 0;
uint32_t fetchRetryMs = kRetryMinMs;

bool due(uint32_t now, uint32_t deadline) {
  return static_cast<int32_t>(now - deadline) >= 0;
}

Form classify(int code) {
  switch (code) {
    case 0: case 1: case 2: case 3: case 45: case 48:
      return Form::Sunny;
    case 51: case 53: case 55: case 56: case 57: case 61: case 63: case 65:
    case 66: case 67: case 80: case 81: case 82: case 95: case 96: case 99:
      return Form::Rainy;
    case 71: case 73: case 75: case 77: case 85: case 86:
      return Form::Snow;
    default:
      return Form::Idle;
  }
}

bool validReading(const Reading& reading) {
  return reading.time >= kEarliestTime && classify(reading.code) != Form::Idle;
}

void startAp(bool allowRetry = false) {
  snprintf(apName, sizeof(apName), "Castform-%04X",
           static_cast<unsigned>((ESP.getEfuseMac() >> 32) & 0xFFFF));
  WiFi.mode(allowRetry ? WIFI_AP_STA : WIFI_AP);
  if (WiFi.softAP(apName, CF_AP_PASSWORD, CF_AP_CHANNEL, false, 2)) {
    esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW_HT20);
    fallbackActive = allowRetry;
    network = Network::LocalAp;
    Serial.printf("Join %s, then open http://%s\n", apName, WiFi.softAPIP().toString().c_str());
  } else {
    network = Network::Off;
    Serial.println("Local AP initialization failed.");
  }
}

void joinProfile(unsigned index, uint32_t now) {
  slot = index;
  retryPending = false;
  network = Network::Joining;
  joinDeadline = now + (firstPass ? 6000 : kStationTimeoutMs);
#if CASTFORM_PROFILE == CF_WEATHER
  timedOut = false;
  associated = false;
  disconnectReason = 0;
#endif
  Serial.printf("Joining Wi-Fi slot %u.\n", slot + 1);
  WiFi.begin(profiles[slot].ssid, profiles[slot].password, firstPass ? bootChannel[slot] : 0);
}

void scheduleRetry(uint32_t now) {
  firstPass = false;
  // Keep local controls reachable during subsequent rounds, with a capped backoff.
  if (!fallbackActive) startAp(true);
  else network = Network::LocalAp;
  retryPending = true;
  nextReconnect = now + reconnectMs;
  reconnectMs = min(kRetryMaxMs, reconnectMs * 2);
}

void finishBootScan(uint32_t now) {
  const int count = WiFi.scanComplete();
  if (count == WIFI_SCAN_RUNNING) return;
  // A failed scan gives no visibility information. Try the original list directly.
  firstPass = count >= 0;
  for (int i = 0; i < count && i < 256; ++i) {
    if (WiFi.encryptionType(i) == WIFI_AUTH_WPA2_ENTERPRISE) continue;
    const String ssid = WiFi.SSID(i);
    for (unsigned j = 0; j < profileCount; ++j) {
      if (!bootChannel[j] && profiles[j].ssid[0] && ssid == profiles[j].ssid) {
        bootChannel[j] = WiFi.channel(i);
      }
    }
  }
  WiFi.scanDelete();
  const unsigned first = nextProfile(0);
  if (first == profileCount) scheduleRetry(now);
  else joinProfile(first, now);
}

void updateStation(uint32_t now) {
  if (network == Network::Scanning) {
    finishBootScan(now);
    return;
  }
  // A forced AP or an empty configuration never starts station attempts.
  if (retryPending) {
    if (due(now, nextReconnect)) joinProfile(nextProfile(0), now);
    return;
  }
  if (network != Network::Joining && network != Network::Station) return;
  if (WiFi.status() == WL_CONNECTED) {
    if (network != Network::Station) {
      if (fallbackActive) {
        WiFi.mode(WIFI_STA);
        fallbackActive = false;
      }
      firstPass = false;
      network = Network::Station;
      configTime(0, 0, "pool.ntp.org", "time.google.com");
      requestWeatherRefresh();
      Serial.printf("STA connected (slot %u). Open http://%s\n", slot + 1,
                    WiFi.localIP().toString().c_str());
    }
    stationJoined = true;
    reconnectMs = kRetryMinMs;
    return;
  }

  if (network == Network::Station) {
    ++generation;
    fresh = false;
    joinProfile(nextProfile(0), now);
    return;
  }
  if (!due(now, joinDeadline)) return;
#if CASTFORM_PROFILE == CF_WEATHER
  timedOut = true;
  timeoutReason = disconnectReason.load();
  timeoutAssociated = associated.load();
  printWifiDiagnostics();
#endif
  WiFi.disconnect();
  const unsigned next = nextProfile(slot + 1);
  if (next < profileCount) {
    joinProfile(next, now);
    return;
  }

  scheduleRetry(now);
}

Reading fetchReading() {

  char url[180];
  snprintf(url, sizeof(url), "https://api.open-meteo.com/v1/forecast"
           "?latitude=%.6f&longitude=%.6f&current=weather_code&timeformat=unixtime",
           kLatitude, kLongitude);
  NetworkClientSecure client;
  client.setCACert(kWeatherRoots);
  client.setHandshakeTimeout(5);
  HTTPClient http;
  http.setConnectTimeout(3500);
  http.setTimeout(3500);
  http.useHTTP10(true);

  Reading reading{0, -1};
  if (http.begin(client, url)) {
    const int status = http.GET();
    if (status == HTTP_CODE_OK) {
      JsonDocument payload;
      if (!deserializeJson(payload, http.getStream())) {
        reading.time = payload["current"]["time"] | 0U;
        reading.code = payload["current"]["weather_code"] | -1;
      }
    }
    if (!validReading(reading)) {
      Serial.printf("Weather request failed or data was invalid (HTTP %d).\n", status);
    }
    http.end();
  }
  return reading;
}

void weatherTask(void* argument) {
  const auto requestGeneration = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(argument));
  const WeatherResult result{requestGeneration, fetchReading()};
  xQueueOverwrite(weatherResults, &result);
  vTaskDelete(nullptr);
}

bool canFetchWeather() {
  return !forcedOffline && network == Network::Station && time(nullptr) >= kEarliestTime;
}

void updateWeather(uint32_t now) {
  WeatherResult result;
  if (xQueueReceive(weatherResults, &result, 0) == pdTRUE) {
    requestInFlight = false;
    if (result.generation == generation && canFetchWeather()) {
      fresh = validReading(result.reading);
      if (fresh) {
        lastReading = result.reading;
        const CachedReading cache{kLatitudeE6, kLongitudeE6, lastReading};
        if (cacheReady && weatherStore.putBytes("reading", &cache, sizeof(cache)) != sizeof(cache)) {
          Serial.println("Weather cache could not be written.");
        }
        Serial.printf("Weather live: code %d, time %lu, form %s\n", lastReading.code,
                      static_cast<unsigned long>(lastReading.time), formName(weatherForm()));
        nextFetch = now + kPollMs;
        fetchRetryMs = kRetryMinMs;
      } else {
        nextFetch = now + fetchRetryMs;
        fetchRetryMs = min(kRetryMaxMs, fetchRetryMs * 2);
      }
    }
  }
  if (!requestInFlight && canFetchWeather() && due(now, nextFetch)) {
    requestInFlight = xTaskCreate(weatherTask, "castform-weather", 12288,
                                  reinterpret_cast<void*>(static_cast<uintptr_t>(generation)),
                                  1, nullptr) == pdPASS;
    nextFetch = now + kRetryMinMs;
  }
}
}  // namespace

#if CASTFORM_PROFILE == CF_WEATHER
void printWifiDiagnostics() {
  if (!attempted) {
    Serial.println("Wi-Fi join skipped. Check local_config.h.");
    return;
  }
  if (scanned < 0) Serial.printf("Wi-Fi scan failed (%d).\n", scanned);
  else if (matchedChannel[slot]) Serial.printf("Exact SSID match, channel %d, RSSI %d dBm.\n",
                                         matchedChannel[slot], matchedRssi[slot]);
  else Serial.printf("No exact SSID match among %d visible networks.\n", scanned);
  const unsigned reason = timedOut ? timeoutReason : disconnectReason.load();
  Serial.printf("Join: %s, associated at least once: %s, obtained IP: %s\n",
                timedOut ? "timed out" : networkName(),
                (timedOut ? timeoutAssociated : associated.load()) ? "yes" : "no",
                stationJoined ? "yes" : "no");
  if (reason) Serial.printf("Last disconnect: %u (%s)\n", reason,
                            WiFi.STA.disconnectReasonName(static_cast<wifi_err_reason_t>(reason)));
}
#endif

void beginNetworking(bool forceAp) {
  if (config::weather) {
    cacheReady = weatherStore.begin("cf-weather");
    CachedReading cache{};
    if (cacheReady && weatherStore.getBytesLength("reading") == sizeof(cache) &&
        weatherStore.getBytes("reading", &cache, sizeof(cache)) == sizeof(cache) &&
        cache.latitude == kLatitudeE6 && cache.longitude == kLongitudeE6) {
      lastReading = cache.reading;
    }
    weatherResults = xQueueCreate(1, sizeof(WeatherResult));
  }

  WiFi.persistent(false);
  const unsigned first = nextProfile(0);
  if (config::weather && !forceAp && first < profileCount) {
    WiFi.mode(WIFI_STA);
    esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW_HT20);
    WiFi.setAutoReconnect(false);
#if CASTFORM_PROFILE == CF_WEATHER
    scanConfiguredNetworks();
#elif CASTFORM_PROFILE == CF_FULL
    WiFi.setScanTimeout(4000);
    if (WiFi.scanNetworks(true, false, false, 120) == WIFI_SCAN_RUNNING) {
      network = Network::Scanning;
      return;
    }
#endif
    joinProfile(first, millis());
  } else {
    startAp();
  }
}

void updateNetworking(uint32_t now) {
  updateStation(now);
  // ESPmDNS tracks the predefined AP and station interfaces across reconnects.
  static bool advertised = false;
  static uint32_t nextAttempt = 0;
  if (!advertised && (network == Network::Station || network == Network::LocalAp ||
                      fallbackActive) && due(now, nextAttempt)) {
    if (MDNS.begin("castform") && MDNS.addService("http", "tcp", 80)) {
      advertised = true;
      Serial.println("Control page: http://castform.local/");
    } else {
      MDNS.end();
      nextAttempt = now + kRetryMinMs;
    }
  }
  if (weatherResults != nullptr) {
    updateWeather(now);
  }
}

unsigned wifiSlot() {
  if (network == Network::Station || network == Network::Joining) return slot + 1;
  return 0;
}

const char* networkName() {
  if (fallbackActive) return apName;
  switch (network) {
    case Network::Station: return "Wi-Fi station";
    case Network::LocalAp: return apName;
    case Network::Scanning: return "Wi-Fi scanning";
    case Network::Joining: return "Wi-Fi joining";
    default: return "Offline";
  }
}

const char* displayNetworkName() {
  if (network == Network::Station) return profiles[slot].ssid;
  return networkName();
}

String networkAddress() {
  if (network == Network::Station) {
    return WiFi.localIP().toString();
  }
  if (network == Network::LocalAp || fallbackActive) {
    return WiFi.softAPIP().toString();
  }
  return "";
}

const char* weatherSource() {
  if (fresh) {
    return "Live";
  }
  return validReading(lastReading) ? "Cached" : "Default";
}

Form weatherForm() {
  return validReading(lastReading) ? classify(lastReading.code) : Form::Sunny;
}

int weatherCode() {
  return validReading(lastReading) ? lastReading.code : -1;
}

uint32_t weatherTime() {
  return validReading(lastReading) ? lastReading.time : 0;
}

void forceWeatherOffline(bool offline) {
  forcedOffline = offline;
  fresh = false;
  requestWeatherRefresh();
}

void requestWeatherRefresh() {
  ++generation;
  nextFetch = millis();
  fetchRetryMs = kRetryMinMs;
}
