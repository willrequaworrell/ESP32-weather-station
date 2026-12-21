#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <atomic>
#include "EPD.h"
#include "config.local.h"
#include "provider_roots.h"
#include "dashboard.h"
#include "render.h"
#include "setup_portal.h"
#include "home_button.h"
#include "saved_wifi.h"
#include "qrcode.h"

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
WifiStore wifiStore;
SetupPortal portal;
Credentials savedWifi;
bool portalOpen = false;
unsigned joinedAt = 0;
bool waitingForAddress = false;
constexpr int HomeButtonPin = 2;

HomeButton homeButton;
std::atomic<bool> setupRequested{false};
esp_timer_handle_t homeTimer = nullptr;

void sampleHomeButton(void*) {
  if (homeButton.sample(digitalRead(HomeButtonPin) == LOW, millis()) == HomePress::Hold)
    setupRequested.store(true);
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
  if (waitingForAddress && !radio.connected() && millis() - joinedAt < ClockTimeoutMs) return;
  waitingForAddress = false;
  if (savedWifi.valid()) {
    const WifiNetwork networks[] = {{savedWifi.ssid.c_str(), savedWifi.password.c_str()}};
    wifi.connect(radio, networks);
  }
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

void showBitmap() {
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
  const auto dashboard = refreshCycle.update(transport, networkClock, tides, wasOnline);
  hadTime = dashboard.timeAvailable;
  renderDashboard(bitmap, dashboard, config::HomeLocation);
  showBitmap();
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
  initializePanel();
  EPD_Display_Clear();
  EPD_Update();
  savedWifi = wifiStore.load();
  if (WifiSetup{}.startOnBoot(savedWifi)) startWifiSetup(); else refreshPanel();
}

void loop() {
  if (!homeTimer) sampleHomeButton(nullptr);
  const bool requested = setupRequested.exchange(false);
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
    delay(10);
    return;
  }
  if (requested) { startWifiSetup(); return; }
  if (!savedWifi.valid()) { delay(10); return; }
  if (!radio.connected()) {
    wasOnline = false;
    connectAndSynchronize();
  }
  std::time_t instant;
  const auto elapsed = millis() - lastRefreshStart;
  if (elapsed >= refreshCycle.nextDisplaySeconds() * 1000UL ||
      (!wasOnline && radio.connected() && elapsed >= 30000UL) || (!hadTime && networkClock.now(instant))) refreshPanel();
  delay(10);
}
