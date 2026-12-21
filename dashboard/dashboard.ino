#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_sntp.h>
#include <atomic>
#include "EPD.h"
#include "config.local.h"
#include "provider_roots.h"
#include "legacy_wifi_config.h"
#include "dashboard.h"
#include "render.h"

namespace {
using namespace coastal;
constexpr unsigned ClockTimeoutMs = 10000;
constexpr unsigned HttpTimeoutMs = 10000;
constexpr unsigned BodyDeadlineMs = 15000;
constexpr size_t MaxBodyBytes = 4096;
constexpr std::time_t EarliestValidTime = 1704067200;
static_assert(config::RefreshSeconds >= 60 && config::RefreshSeconds <= 3600, "Refresh range: 60–3600 seconds");
static_assert(config::Latitude >= -90 && config::Latitude <= 90, "Invalid latitude");
static_assert(config::Longitude >= -180 && config::Longitude <= 180, "Invalid longitude");

struct StationRadio {
  bool connected() const { return WiFi.status() == WL_CONNECTED; }
  void begin(const WifiNetwork &network) { WiFi.begin(network.ssid, network.password); }
  void cancel() { WiFi.disconnect(); }
  unsigned now() const { return millis(); }
  void wait(unsigned ms) { delay(ms); }
};

StationRadio radio;
WifiRetry wifi;

class NetworkClock : public Clock {
  static std::atomic<std::time_t> synchronizedAt;
  static void onSync(struct timeval* instant) { synchronizedAt.store(instant->tv_sec); }
public:
  std::time_t lastSync() const { return synchronizedAt.load(); }
  void begin() {
    sntp_set_time_sync_notification_cb(onSync);
    configTzTime(config::TimeZone, "pool.ntp.org", "time.nist.gov");
  }
  bool now(std::time_t& time) override {
    if (lastSync() < EarliestValidTime) return false;
    time = std::time(nullptr);
    return time >= EarliestValidTime;
  }
};
std::atomic<std::time_t> NetworkClock::synchronizedAt{0};

bool httpsGet(const char* url, const char* roots, size_t limit, std::string& body) {
  esp_http_client_config_t httpConfig{};
  httpConfig.url = url;
  httpConfig.cert_pem = roots;
  httpConfig.timeout_ms = HttpTimeoutMs;
  httpConfig.disable_auto_redirect = true;
  auto client = esp_http_client_init(&httpConfig);
  if (!client) return false;
  bool received = false;
  if (esp_http_client_open(client, 0) == ESP_OK) {
    const auto length = esp_http_client_fetch_headers(client);
    if (length >= 0 && length <= static_cast<int>(limit) && esp_http_client_get_status_code(client) == 200) {
      const auto start = millis();
      char buffer[512];
      bool drained = false;
      while (millis() - start < BodyDeadlineMs) {
        const int count = esp_http_client_read(client, buffer, sizeof buffer);
        if (count == 0) { drained = true; break; }
        if (count < 0 || body.size() + count > limit) break;
        body.append(buffer, count);
      }
      received = drained && !body.empty() && esp_http_client_is_complete_data_received(client) &&
                 millis() - start < BodyDeadlineMs;
    }
    esp_http_client_close(client);
  }
  if (!received) Serial.printf("HTTPS failed or incomplete (status %d)\n", esp_http_client_get_status_code(client));
  esp_http_client_cleanup(client);
  return received;
}

class OpenMeteoTransport : public WeatherTransport {
  NetworkClock& clock;
public:
  explicit OpenMeteoTransport(NetworkClock& clock) : clock(clock) {}
  bool fetch(std::string& body) override {
    std::time_t time;
    if (!radio.connected() || !clock.now(time)) return false;
    char url[512];
    snprintf(url, sizeof url,
             "https://api.open-meteo.com/v1/forecast?latitude=%.6f&longitude=%.6f"
             "&current=temperature_2m,weather_code,is_day,wind_speed_10m,wind_direction_10m"
             "&daily=temperature_2m_max,temperature_2m_min,uv_index_max,sunrise,sunset,moon_phase"
             "&hourly=temperature_2m,weather_code,is_day&timeformat=unixtime&timezone=auto&forecast_days=2"
             "&temperature_unit=fahrenheit&wind_speed_unit=mph",
             config::Latitude, config::Longitude);
    return httpsGet(url, WeatherRoots, MaxBodyBytes, body);
  }
};

constexpr size_t MaxTideBodyBytes = 12 * 1024;
class NoaaTransport : public TideTransport {
public:
  bool fetch(const std::string& url, std::string& body) override {
    return radio.connected() && httpsGet(url.c_str(), TideRoot, MaxTideBodyBytes, body);
  }
};
NoaaTransport tides;
struct PredictionStore : TideStorage {
  std::string load() override {
    Preferences prefs;
    if (!prefs.begin("coastal", true)) return {};
    const auto size = prefs.getBytesLength("predictions");
    if (!size || size > 1024) return {};
    std::string bytes(size, '\0');
    if (prefs.getBytes("predictions", &bytes[0], size) != size) return {};
    return bytes;
  }
  void save(const std::string& bytes) override {
    Preferences prefs;
    if (bytes.empty() || !prefs.begin("coastal", false) ||
        prefs.putBytes("predictions", bytes.data(), bytes.size()) != bytes.size())
      Serial.println("Tide cache write failed");
  }
};
PredictionStore predictions;
DashboardRefresh refreshCycle(config::RefreshSeconds, &predictions);
NetworkClock networkClock;
OpenMeteoTransport transport(networkClock);
Bitmap bitmap;
uint8_t framebuffer[EPD_W * EPD_H / 8];
unsigned long lastRefreshStart;
bool timeConfigured = false;
bool wasOnline = false;
bool hadTime = false;

void connectAndSynchronize() {
  wifi.connect(radio, config::WifiNetworks);
  if (!radio.connected()) return;
  if (!timeConfigured) {
    networkClock.begin();
    timeConfigured = true;
  }
  const auto start = millis();
  std::time_t time;
  while (!networkClock.now(time) && millis() - start < ClockTimeoutMs) delay(100);
}

void initializePanel() {
  EPD_GPIOInit();
  Paint_NewImage(framebuffer, EPD_W, EPD_H, Rotation, WHITE);
  Paint_Clear(WHITE);
  EPD_FastMode1Init();
}

void refreshPanel() {
  connectAndSynchronize();
  wasOnline = radio.connected();
  Serial.println(wasOnline ? "Wi-Fi connected" : "Wi-Fi offline");
  const auto dashboard = refreshCycle.update(transport, networkClock, tides, wasOnline);
  lastRefreshStart = millis();
  hadTime = dashboard.timeAvailable;
  renderDashboard(bitmap, dashboard, config::HomeLocation);
  initializePanel();
  EPD_ShowPicture(0, 0, Width, Height, bitmap.data(), WHITE);
  EPD_Display(framebuffer);
  EPD_FastUpdate();
  EPD_DeepSleep();
  const auto warning = dashboard.weatherWarning();
  Serial.println(*warning ? warning : "Weather available");
  if (refreshCycle.weatherRetrySeconds()) Serial.printf("Weather retry in %u s from tick\n", refreshCycle.weatherRetrySeconds());
  if (refreshCycle.tideRetrySeconds()) Serial.printf("Tide retry in %u s from tick\n", refreshCycle.tideRetrySeconds());
  Serial.println(dashboard.tideStale ? "Tides stale" : dashboard.tide.now ? "Tides available" : "Tides unavailable");
  Serial.println(dashboard.localDateTime.c_str());
  Serial.println(dashboard.timeAvailable ? "Clock available" : "Clock unavailable");
}
}

void setup() {
  Serial.begin(115200);
  esp_log_level_set("*", ESP_LOG_NONE);
  setenv("TZ", config::TimeZone, 1);
  tzset();
  constexpr int PanelPowerPin = 7;
  pinMode(PanelPowerPin, OUTPUT);
  digitalWrite(PanelPowerPin, HIGH);
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_STA);
  initializePanel();
  EPD_Display_Clear();
  EPD_Update();
  refreshPanel();
}

void loop() {
  if (!radio.connected()) {
    wasOnline = false;
    connectAndSynchronize();
  }
  std::time_t instant;
  const auto elapsed = millis() - lastRefreshStart;
  if (elapsed >= refreshCycle.nextDisplaySeconds() * 1000UL ||
      (!wasOnline && radio.connected() && elapsed >= 30000UL) || (!hadTime && networkClock.now(instant))) refreshPanel();
  delay(100);
}
