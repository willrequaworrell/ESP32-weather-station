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

int main(int argc, char** argv) {
  setenv("TZ", "EST5EDT,M3.2.0/2,M11.1.0/2", 1);
  tzset();
  FixtureTransport transport;
  FixtureClock clock;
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

  if (argc == 4) {
    preview(argv[1], dashboard);
    preview(argv[2], offline);
    preview(argv[3], snow);
  }
}
