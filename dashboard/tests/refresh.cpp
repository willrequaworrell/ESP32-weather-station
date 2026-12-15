#include "dashboard.h"
#include "render.h"
#include <cassert>
#include <cstdlib>
#include <iostream>
#include <fstream>

using namespace coastal;
struct FixtureTransport : WeatherTransport {
  std::string body = R"({"current_units":{"temperature_2m":"°F","weather_code":"wmo code","is_day":""},"current":{"temperature_2m":37.8,"weather_code":2,"is_day":1}})";
  bool available = true;
  bool fetch(std::string& result) override { result = body; return available; }
};
struct FixtureClock : Clock {
  bool available = true;
  std::time_t instant = 1796829300;
  bool now(std::time_t& result) override { result = instant; return available; }
};

void preview(const char* path, const Dashboard& dashboard) {
  Bitmap bitmap;
  renderDashboard(bitmap, dashboard, "Fixture · Fogland Beach");
  std::ofstream file(path, std::ios::binary);
  file << "P4\n" << Width << " " << Height << "\n";
  file.write(reinterpret_cast<const char*>(bitmap.data()), bitmap.size());
  assert(file.good());
}

struct FixtureTides : TideTransport {
  std::string fail, corrupt;
  bool fetch(const std::string& url, std::string& body) override {
    const auto date = url.find("begin_date=");
    if (date == std::string::npos || url.find("%2018:00&range=48") == std::string::npos ||
        (!fail.empty() && url.find(fail) != std::string::npos)) return false;
    const bool events = url.find("interval=hilo") != std::string::npos;
    std::ifstream input("dashboard/tests/" + url.substr(date + 11, 8) + (events ? "-hilo.json" : "-15.json"));
    body.assign(std::istreambuf_iterator<char>(input), {});
    if (corrupt == "error") body = R"({"error":{"message":"No data"}})";
    else if (corrupt == "truncated") body.resize(body.size() / 2);
    else if (corrupt == "partial") body.erase(body.find('{', 1), body.find('\n') - body.find('{', 1));
    else if (corrupt == "flat" && !events) {
      for (auto pos = body.find("\"v\":\""); pos != std::string::npos; pos = body.find("\"v\":\"", pos + 6))
        body.replace(pos + 5, body.find('"', pos + 5) - pos - 5, "1");
    } else if (!corrupt.empty()) {
      const auto position = body.find(corrupt);
      if (position != std::string::npos) body[position] = 'X';
    }
    return !body.empty();
  }
};

int main(int argc, char** argv) {
  setenv("TZ", "EST5EDT,M3.2.0/2,M11.1.0/2", 1);
  tzset();
  FixtureTransport transport;
  FixtureClock clock;
  FixtureTides tides;
  FixtureClock tideClock;
  tideClock.instant = 1793505600;
  const auto rising = refresh(transport, tideClock, &tides);
  assert(rising.tide.status == TideStatus::Rising);
  assert(rising.tide.nextHigh == "1:00 AM EDT" && rising.tide.nextLow == "5:44 AM");
  tideClock.instant -= 60;
  const auto crossing = refresh(transport, tideClock, &tides);
  assert(crossing.tide.nextHigh == "Sun 1:00 AM EDT");
  tideClock.instant = 1793509200;
  const auto peak = refresh(transport, tideClock, &tides);
  assert(peak.tide.status == TideStatus::High && peak.tide.nextHigh == "12:35 PM");
  tideClock.instant += 3600;
  const auto falling = refresh(transport, tideClock, &tides);
  assert(falling.tide.status == TideStatus::Falling && falling.tide.nextLow == "5:44 AM");
  for (auto interval : {"interval=15", "interval=hilo"}) {
    tides.fail = interval;
    const auto outage = refresh(transport, tideClock, &tides);
    assert(outage.weatherAvailable && outage.tide.status == TideStatus::Unavailable);
  }
  tides.fail.clear();
  for (auto invalid : {"3.182", "2026-11-01 10:44", "0.434", "2026-11-01 04:15", "error", "partial", "truncated", "flat"}) {
    tides.corrupt = invalid;
    assert(refresh(transport, tideClock, &tides).tide.status == TideStatus::Unavailable);
  }
  tides.corrupt.clear();
  for (auto instant : {1793577540, 1793577600}) {
    tideClock.instant = instant;
    const auto rollover = refresh(transport, tideClock, &tides);
    assert(rollover.tide.nextLow == "7:45 PM" && rollover.tide.nextHigh == "Mon 1:07 AM");
  }
  for (auto instant : {1772953140, 1772953200}) {
    tideClock.instant = instant;
    assert(refresh(transport, tideClock, &tides).tide.nextLow == "4:54 AM");
  }
  transport.available = false;
  tideClock.instant = 1793529840;
  const auto trough = refresh(transport, tideClock, &tides);
  assert(!trough.weatherAvailable && trough.tide.status == TideStatus::Low && trough.tide.nextLow == "7:45 PM");
  transport.available = true;
  tideClock.available = false;
  assert(refresh(transport, tideClock, &tides).tide.status == TideStatus::Unavailable);
  std::cout << "Refresh handles tide turns, midnight, both DST changes and independent outages\n";
  const auto dashboard = refresh(transport, clock);
  assert(dashboard.weatherAvailable);
  assert(dashboard.fahrenheit == 38);
  assert(dashboard.condition == "Partly cloudy");
  assert(dashboard.icon == Icon::PartlyCloudy);
  assert(dashboard.timeAvailable);
  assert(dashboard.localDateTime == "Updated Wed, Dec 9 · 10:15 AM");
  std::cout << "Refresh displays normalized current weather and synchronized time\n";

  transport.body = R"({"current":{"weather_code":2}})";
  assert(!refresh(transport, clock).weatherAvailable);
  transport.body = "not JSON";
  assert(!refresh(transport, clock).weatherAvailable);
  transport.available = false;
  const auto offline = refresh(transport, clock);
  assert(!offline.weatherAvailable && offline.timeAvailable);
  assert(offline.localDateTime == "Updated Wed, Dec 9 · 10:15 AM");
  clock.available = false;
  assert(!refresh(transport, clock).timeAvailable);
  assert(refresh(transport, clock).localDateTime == "Time unavailable");
  std::cout << "Refresh reports unavailable weather and time independently\n";
  transport.available = true;
  clock.available = true;
  transport.body = R"({"current_units":{"temperature_2m":"°F"},"current":{"temperature_2m":-4.6,"weather_code":75,"is_day":0}})";
  const auto snow = refresh(transport, clock);
  assert(snow.weatherAvailable && snow.fahrenheit == -5 && snow.condition == "Snow");
  transport.body = R"({"current_units":{"temperature_2m":"°F"},"current":{"temperature_2m":0,"weather_code":999,"is_day":1}})";
  assert(!refresh(transport, clock).weatherAvailable);
  std::cout << "Refresh recovers and maps supported weather codes only\n";

  transport.body = R"({"current_units":{"temperature_2m":"°C"},"current":{"temperature_2m":20,"weather_code":0,"is_day":1}})";
  assert(!refresh(transport, clock).weatherAvailable);
  transport.body = R"({"current_units":{"temperature_2m":"°F"},"current":{"temperature_2m":20,"weather_code":0}})";
  assert(!refresh(transport, clock).weatherAvailable);
  transport.body = R"({"current_units":{"temperature_2m":"°F"},"current":{"temperature_2m":20,"weather_code":0,"is_day":0}})";
  assert(refresh(transport, clock).icon == Icon::Moon);
  clock.available = false;
  const auto withoutTime = refresh(transport, clock);
  assert(withoutTime.weatherAvailable && !withoutTime.timeAvailable);
  assert(withoutTime.localDateTime == "Time unavailable");
  clock.available = true;
  clock.instant = 1783224300;
  assert(refresh(transport, clock).localDateTime == "Updated Sun, Jul 5 · 12:05 AM");
  clock.instant = 1793512740;
  assert(refresh(transport, clock).localDateTime == "Updated Sun, Nov 1 · 1:59 AM");
  clock.instant = 1793512800;
  assert(refresh(transport, clock).localDateTime == "Updated Sun, Nov 1 · 1:00 AM");
  std::cout << "Refresh rejects wrong units, maps night, and handles midnight and DST\n";

  if (argc == 7) {
    preview(argv[1], dashboard);
    preview(argv[2], offline);
    preview(argv[3], snow);
    preview(argv[4], rising);
    preview(argv[5], falling);
    preview(argv[6], crossing);
  }
}
