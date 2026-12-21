#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <esp_heap_caps.h>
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
Diagnostics diagnostics;
DiagnosticsButton homeButton;
constexpr int HomePin = 2;
std::atomic<unsigned> pendingToggle{0};
std::atomic<std::time_t> lastSync{0};
bool showingDiagnostics = false;

void sampleHome(void*) {
  if (homeButton.sample(digitalRead(HomePin) == LOW, millis()))
    pendingToggle.fetch_xor(1);
}

bool applyDiagnosticsToggle() {
  if (!pendingToggle.exchange(0)) return false;
  showingDiagnostics = !showingDiagnostics;
  return true;
}

void recordTimeSync(struct timeval* time) { lastSync.store(time->tv_sec); }

class NetworkClock : public Clock {
public:
  bool now(std::time_t& time) override {
    time = std::time(nullptr);
    return time >= EarliestValidTime;
  }
};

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

bool timedHttpsGet(RequestStats& stats, const char* url, const char* roots, size_t limit, std::string& body) {
  const auto start = millis();
  const bool success = httpsGet(url, roots, limit, body);
  stats.record(millis() - start);
  return success;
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
    return timedHttpsGet(diagnostics.weatherRequests, url, WeatherRoots, MaxBodyBytes, body);
  }
};

constexpr size_t MaxTideBodyBytes = 12 * 1024;
class NoaaTransport : public TideTransport {
public:
  bool fetch(const std::string& url, std::string& body) override {
    if (!radio.connected()) return false;
    return timedHttpsGet(diagnostics.tideRequests, url.c_str(), TideRoot, MaxTideBodyBytes, body);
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
Dashboard dashboard;
unsigned long lastRefreshStart;
bool timeConfigured = false;
bool wasOnline = false;
bool hadTime = false;

void connectAndSynchronize() {
  wifi.connect(radio, config::WifiNetworks);
  if (!radio.connected()) return;
  if (!timeConfigured) {
    configTzTime(config::TimeZone, "pool.ntp.org", "time.nist.gov");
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

void showPanel() {
  if (showingDiagnostics) {
    diagnostics.uptimeSeconds = esp_timer_get_time() / 1000000;
    diagnostics.online = radio.connected();
    diagnostics.rssi = diagnostics.online ? WiFi.RSSI() : 0;
    diagnostics.syncedAt = lastSync.load();
    constexpr auto InternalHeap = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    diagnostics.freeHeap = heap_caps_get_free_size(InternalHeap);
    diagnostics.minHeap = heap_caps_get_minimum_free_size(InternalHeap);
    diagnostics.largestBlock = heap_caps_get_largest_free_block(InternalHeap);
    ++diagnostics.diagnosticsRefreshes;
    renderDiagnostics(bitmap, diagnostics.rows());
  } else {
    ++diagnostics.dashboardRefreshes;
    renderDashboard(bitmap, dashboard, config::HomeLocation);
  }
  initializePanel();
  EPD_ShowPicture(0, 0, Width, Height, bitmap.data(), WHITE);
  EPD_Display(framebuffer);
  EPD_FastUpdate();
  EPD_DeepSleep();
}

void refreshPanel() {
  connectAndSynchronize();
  wasOnline = radio.connected();
  Serial.println(wasOnline ? "Wi-Fi connected" : "Wi-Fi offline");
  lastRefreshStart = millis();
  dashboard = refreshCycle.update(transport, networkClock, tides, wasOnline);
  hadTime = dashboard.timeAvailable;
  diagnostics.weatherAt = refreshCycle.weatherLastUpdate();
  diagnostics.tideAt = refreshCycle.tideLastUpdate();
  diagnostics.weatherRetrying = refreshCycle.weatherRetrySeconds() != 0;
  diagnostics.tideRetrying = refreshCycle.tideRetrySeconds() != 0;
  diagnostics.weatherProblem = dashboard.weatherStale ? WeatherProblem::Stale :
                               dashboard.weatherPartial ? WeatherProblem::Partial :
                               !dashboard.weatherAvailable ? WeatherProblem::Unavailable : WeatherProblem::None;
  diagnostics.tideProblem = dashboard.tideStale ? TideProblem::Stale :
                            !dashboard.tide.now ? TideProblem::Unavailable : TideProblem::None;
  applyDiagnosticsToggle();
  showPanel();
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
  sntp_set_time_sync_notification_cb(recordTimeSync);
  pinMode(HomePin, INPUT_PULLUP);
  esp_timer_create_args_t buttonArgs{};
  buttonArgs.callback = sampleHome;
  esp_timer_handle_t buttonTimer;
  if (esp_timer_create(&buttonArgs, &buttonTimer) != ESP_OK ||
      esp_timer_start_periodic(buttonTimer, 10000) != ESP_OK)
    Serial.println("Diagnostics button unavailable");
  initializePanel();
  EPD_Display_Clear();
  EPD_Update();
  refreshPanel();
}

void loop() {
  if (applyDiagnosticsToggle()) showPanel();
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
