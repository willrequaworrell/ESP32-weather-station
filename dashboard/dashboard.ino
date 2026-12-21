#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include <esp_attr.h>
#include <esp_sntp.h>
#include <esp_system.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <atomic>
#include "EPD.h"
#include "spi.h"
#include "config.local.h"
#include "provider_roots.h"
#include "dashboard.h"
#include "render.h"
#include "setup_portal.h"
#include "home_button.h"
#include "saved_wifi.h"
#include "qrcode.h"

#include "https.h"
#include "recovery.h"
#include "diagnostics.h"

namespace {
constexpr uint32_t PanelBudgetMs = 10000;
uint32_t panelStarted;
struct PanelTimeout {};
}

void EPD_READBUSY() {
  while (millis() - panelStarted < PanelBudgetMs) {
    if (EPD_ReadBUSY == 0) return;
    delay(10);
  }
  throw PanelTimeout{};
}

namespace {
using namespace coastal;
constexpr unsigned ClockTimeoutMs = 10000;
constexpr size_t MaxBodyBytes = 4096;
constexpr std::time_t EarliestValidTime = 1704067200;
std::atomic<uint32_t> dashboardHeartbeat{0};
void markDashboardProgress() { dashboardHeartbeat.store(millis()); }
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
WifiStore wifiStore;
SetupPortal portal;
Credentials savedWifi;
bool portalOpen = false;
unsigned joinedAt = 0;
bool waitingForAddress = false;
constexpr int HomeButtonPin = 2;

HomeRequests homeRequests;
Diagnostics diagnostics;
bool showingDiagnostics = false;
esp_timer_handle_t homeTimer = nullptr;

void sampleHomeButton(void*) {
  homeRequests.sample(digitalRead(HomeButtonPin) == LOW, millis());
}

void startHomeButton() {
  const esp_timer_create_args_t args = {sampleHomeButton, nullptr, ESP_TIMER_TASK, "home", true};
  if (esp_timer_create(&args, &homeTimer) == ESP_OK &&
      esp_timer_start_periodic(homeTimer, 10000) != ESP_OK) {
    esp_timer_delete(homeTimer);
    homeTimer = nullptr;
  }
}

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

bool timedHttpsGet(RequestStats& stats, const char* url, const char* host, const char* roots, size_t limit, std::string& body) {
  markDashboardProgress();
  const auto start = millis();
  const bool success = httpsGet(url, host, roots, limit, body);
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
    return timedHttpsGet(diagnostics.weatherRequests, url, "api.open-meteo.com", WeatherRoots, MaxBodyBytes, body);
  }
};

constexpr size_t MaxTideBodyBytes = 12 * 1024;
class NoaaTransport : public TideTransport {
public:
  bool fetch(const std::string& url, std::string& body) override {
    return radio.connected() && timedHttpsGet(diagnostics.tideRequests, url.c_str(), "api.tidesandcurrents.noaa.gov", TideRoot, MaxTideBodyBytes, body);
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
Dashboard dashboard;
uint8_t framebuffer[EPD_W * EPD_H / 8];
unsigned long lastRefreshStart;
bool timeConfigured = false;
bool wasOnline = false;
bool hadTime = false;

constexpr uint32_t RecoveryMarker = 0x57415443;
RTC_NOINIT_ATTR uint32_t recoveryMarker;
bool dashboardStarted = false;

void connectAndSynchronize() {
  markDashboardProgress();
  if (waitingForAddress && !radio.connected() && millis() - joinedAt < ClockTimeoutMs) return;
  waitingForAddress = false;
  if (savedWifi.valid()) {
    const WifiNetwork networks[] = {{savedWifi.ssid.c_str(), savedWifi.password.c_str()}};
    wifi.connect(radio, networks);
  }
  markDashboardProgress();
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

void showBitmap() {
  markDashboardProgress();
  panelStarted = millis();
  try {
    initializePanel();
    EPD_ShowPicture(0, 0, Width, Height, bitmap.data(), WHITE);
    EPD_Display(framebuffer);
    EPD_FastUpdate();
    EPD_DeepSleep();
  } catch (const PanelTimeout&) {
    Serial.println("Panel busy deadline exceeded");
  }
}

void showPanel() {
  if (showingDiagnostics) {
    diagnostics.uptimeSeconds = esp_timer_get_time() / 1000000;
    diagnostics.online = radio.connected();
    diagnostics.rssi = diagnostics.online ? WiFi.RSSI() : 0;
    diagnostics.syncedAt = networkClock.lastSync();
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
  showBitmap();
}

void refreshPanel() {
  connectAndSynchronize();
  wasOnline = radio.connected();
  Serial.println(wasOnline ? "Wi-Fi connected" : "Wi-Fi offline");
  dashboard = refreshCycle.update(transport, networkClock, tides, wasOnline);
  lastRefreshStart = millis();
  hadTime = dashboard.timeAvailable;
  diagnostics.weatherAt = refreshCycle.weatherLastUpdate();
  diagnostics.tideAt = refreshCycle.tideLastUpdate();
  diagnostics.weatherRetrying = refreshCycle.weatherRetrySeconds() != 0;
  diagnostics.tideRetrying = refreshCycle.tideRetrySeconds() != 0;
  diagnostics.weatherProblem = (dashboard.weatherDelayed || dashboard.weatherExpired) ? WeatherProblem::Stale :
                               dashboard.weatherPartial ? WeatherProblem::Partial :
                               !dashboard.weatherAvailable ? WeatherProblem::Unavailable : WeatherProblem::None;
  diagnostics.tideProblem = dashboard.tideStale ? TideProblem::Stale :
                            !dashboard.tide.now ? TideProblem::Unavailable : TideProblem::None;
  showPanel();
  const auto warning = dashboard.weatherWarning();
  Serial.println(*warning ? warning : "Weather available");
  if (refreshCycle.weatherRetrySeconds()) Serial.printf("Weather retry in %u s from tick\n", refreshCycle.weatherRetrySeconds());
  if (refreshCycle.tideRetrySeconds()) Serial.printf("Tide retry in %u s from tick\n", refreshCycle.tideRetrySeconds());
  Serial.println(dashboard.tideStale ? "Tides stale" : dashboard.tide.now ? "Tides available" : "Tides unavailable");
  Serial.println(dashboard.localDateTime.c_str());
  Serial.println(dashboard.timeAvailable ? "Clock available" : "Clock unavailable");
}

void showSetupClosed() {
  renderWifiSetup(bitmap, {}, {}, SetupPortal::Address, 0, nullptr, nullptr);
  showBitmap();
}

void startWifiSetup() {
  portalOpen = portal.start();
  if (!portalOpen) {
    if (savedWifi.valid()) refreshPanel(); else showSetupClosed();
    return;
  }
  const String payload = "WIFI:T:WPA;S:" + portal.networkName() + ";P:" + portal.setupSecret() + ";;";
  constexpr uint8_t Version = 4;
  uint8_t modules[qrcode_getBufferSize(Version)];
  QRCode qr{};
  const bool encoded = qrcode_initText(&qr, modules, Version, ECC_MEDIUM, payload.c_str()) == 0;
  renderWifiSetup(bitmap, portal.networkName().c_str(), portal.setupSecret().c_str(), SetupPortal::Address,
                  encoded ? qr.size : 0, &qr, [](void* code, int col, int row) {
                    return qrcode_getModule(static_cast<QRCode*>(code), col, row);
                  });
  showBitmap();
}

void dashboardTick() {
  const auto requested = homeRequests.take();
  if (portalOpen) {
    const auto state = portal.poll(wifiStore);
    if (state == SetupState::Success || state == SetupState::Expired) {
      portalOpen = false;
      if (state == SetupState::Success) {
        savedWifi = wifiStore.load();
        joinedAt = millis();
        waitingForAddress = true;
      }
      wifi = WifiRetry{};
      if (savedWifi.valid()) refreshPanel(); else showSetupClosed();
    }
    return;
  }
  if (requested == HomePress::Hold) {
    showingDiagnostics = false;
    startWifiSetup();
    return;
  }
  if (!savedWifi.valid()) return;
  if (requested == HomePress::Short) {
    showingDiagnostics = !showingDiagnostics;
    showPanel();
    return;
  }
  if (!radio.connected()) {
    wasOnline = false;
    connectAndSynchronize();
  }
  std::time_t instant;
  const auto elapsed = millis() - lastRefreshStart;
  if (elapsed >= refreshCycle.nextDisplaySeconds() * 1000UL ||
      (!wasOnline && radio.connected() && elapsed >= 30000UL) || (!hadTime && networkClock.now(instant))) refreshPanel();
}

void runDashboard(void*) {
  panelStarted = millis();
  try {
    initializePanel();
    EPD_Display_Clear();
    EPD_Update();
  } catch (const PanelTimeout&) {
    Serial.println("Panel busy at startup");
  }
  markDashboardProgress();
  savedWifi = wifiStore.load();
  if (WifiSetup{}.startOnBoot(savedWifi)) startWifiSetup(); else refreshPanel();
  for (;;) {
    markDashboardProgress();
    dashboardTick();
    delay(10);
  }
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
  pinMode(HomeButtonPin, INPUT_PULLUP);
  startHomeButton();
  WiFi.persistent(false);
  WiFi.setAutoReconnect(false);
  WiFi.mode(WIFI_STA);
  if (esp_reset_reason() == ESP_RST_POWERON) recoveryMarker = 0;
  markDashboardProgress();
  dashboardStarted = xTaskCreate(runDashboard, "dashboard", 16384, nullptr, 1, nullptr) == pdPASS;
  if (!dashboardStarted) Serial.println("Dashboard worker unavailable");
}

void loop() {
  if (!homeTimer) sampleHomeButton(nullptr);
  if (dashboardStarted) {
    const auto heartbeat = dashboardHeartbeat.load();
    switch (watchdogAction(millis(), heartbeat, recoveryMarker == RecoveryMarker)) {
      case WatchdogAction::Restart:
        Serial.println("Dashboard worker stopped progressing; restarting once");
        recoveryMarker = RecoveryMarker;
        esp_restart();
        break;
      case WatchdogAction::Rearm:
        recoveryMarker = 0;
        break;
      case WatchdogAction::Wait:
        break;
    }
  }
}
