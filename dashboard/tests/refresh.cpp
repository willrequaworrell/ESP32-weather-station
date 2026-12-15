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
  transport.body = R"({"current_units":{"wind_speed_10m":"mp/h","wind_direction_10m":"°"},
    "current":{"wind_speed_10m":12.6,"wind_direction_10m":292.5}})";
  const auto wind = refresh(transport, clock);
  assert(wind.windMph == "13" && wind.windFrom == "WNW");
  const std::string winter = R"({
    "current_units":{"temperature_2m":"°F","wind_speed_10m":"mp/h","wind_direction_10m":"°"},
    "current":{"temperature_2m":37.8,"weather_code":2,"is_day":1,"wind_speed_10m":13,"wind_direction_10m":315},
    "daily_units":{"time":"iso8601","temperature_2m_max":"°F","temperature_2m_min":"°F",
                   "uv_index_max":"","sunrise":"iso8601","sunset":"iso8601"},
    "daily":{"time":["2026-12-09","2026-12-10"],"temperature_2m_max":[42.8,39],"temperature_2m_min":[30.3,22],
             "uv_index_max":[2,1],"sunrise":["2026-12-09T07:02","2026-12-10T07:03"],
             "sunset":["2026-12-09T16:16","2026-12-10T16:17"]}})";
  transport.body = winter;
  const auto morning = refresh(transport, clock);
  assert(morning.highF == "43" && morning.lowF == "30");
  const char* risks[] = {"Low", "Low", "Low", "Moderate", "Moderate", "Moderate", "High", "High",
                         "Very high", "Very high", "Very high", "Extreme"};
  for (int peak = 0; peak <= 11; ++peak) {
    transport.body = winter;
    transport.body.replace(winter.find("[2,1]") + 1, 1, std::to_string(peak));
    assert(refresh(transport, clock).uvPeak == std::to_string(peak) + " · " + risks[peak]);
  }

  transport.body = winter;
  assert(morning.sunrise == "7:02 AM" && morning.sunset == "4:16 PM" && !morning.sunriseTomorrow);
  clock.instant = 1796850959;
  assert(!refresh(transport, clock).sunriseTomorrow);
  clock.instant = 1796850961;
  const auto evening = refresh(transport, clock);
  assert(evening.sunriseTomorrow && evening.sunrise == "7:03 AM" && evening.sunset == "4:16 PM");
  assert(evening.highF == "43" && evening.lowF == "30" && evening.uvPeak == "2 · Low");
  clock.instant = 1796878800;
  const auto midnight = refresh(transport, clock);
  assert(!midnight.sunriseTomorrow && midnight.sunrise == "7:03 AM" && midnight.sunset == "4:17 PM");
  assert(midnight.highF == "39" && midnight.lowF == "22" && midnight.uvPeak == "1 · Low");
  clock.available = false;
  const auto unsynced = refresh(transport, clock);
  assert(unsynced.sunrise.empty() && unsynced.sunset.empty() && unsynced.highF.empty() && unsynced.uvPeak.empty());
  assert(unsynced.windFrom == "NW");
  clock.available = true;
  clock.instant = 1793504700;
  transport.body = R"({"daily_units":{"time":"iso8601","sunrise":"iso8601","sunset":"iso8601"},
    "daily":{"time":["2026-10-31","2026-11-01"],"sunrise":[null,"2026-11-01T06:17"],
             "sunset":["2026-10-31T17:42","2026-11-01T16:41"]}})";
  const auto fall = refresh(transport, clock);
  assert(fall.sunriseTomorrow && fall.sunrise == "6:17 AM" && fall.sunset == "5:42 PM");
  for (auto instant : {1793512740, 1793512800}) {
    clock.instant = instant;
    const auto repeatedHour = refresh(transport, clock);
    assert(!repeatedHour.sunriseTomorrow && repeatedHour.sunrise == "6:17 AM" && repeatedHour.sunset == "4:41 PM");
  }
  transport.body = R"({"daily_units":{"time":"iso8601","sunrise":"iso8601","sunset":"iso8601"},
    "daily":{"time":["2026-03-07","2026-03-08"],"sunrise":[null,"2026-03-08T07:08"],
             "sunset":["2026-03-07T17:42",null]}})";
  clock.instant = 1772945100;
  const auto spring = refresh(transport, clock);
  assert(spring.sunriseTomorrow && spring.sunrise == "7:08 AM");
  for (auto instant : {1772953140, 1772953200}) {
    clock.instant = instant;
    const auto gap = refresh(transport, clock);
    assert(!gap.sunriseTomorrow && gap.sunrise == "7:08 AM" && gap.sunset.empty());
  }
  clock.instant = 1783215900;
  transport.body = R"({
    "current_units":{"temperature_2m":"°F","wind_speed_10m":"mp/h","wind_direction_10m":"°"},
    "current":{"temperature_2m":101,"weather_code":95,"is_day":0,"wind_speed_10m":105,"wind_direction_10m":337.5},
    "daily_units":{"time":"iso8601","temperature_2m_max":"°F","temperature_2m_min":"°F",
                   "uv_index_max":"","sunrise":"iso8601","sunset":"iso8601"},
    "daily":{"time":["2026-07-04","2026-07-05"],"temperature_2m_max":[106],"temperature_2m_min":[75],
             "uv_index_max":[9.8],"sunrise":["2026-07-04T05:15","2026-07-05T05:16"],"sunset":["2026-07-04T20:22"]}})";
  const auto summer = refresh(transport, clock);
  assert(summer.sunriseTomorrow && summer.sunrise == "5:16 AM" && summer.sunset == "8:22 PM");
  assert(summer.uvPeak == "10 · Very high" && summer.windFrom == "NNW");
  transport.body = R"({"current_units":{"wind_speed_10m":"km/h","wind_direction_10m":"°"},
    "current":{"wind_speed_10m":10,"wind_direction_10m":360},
    "daily_units":{"time":"iso8601","temperature_2m_max":"°C","temperature_2m_min":"°F",
                   "uv_index_max":"","sunrise":"iso8601","sunset":"iso8601"},
    "daily":{"time":["2026-07-04"],"temperature_2m_max":[40],"temperature_2m_min":[0],
             "uv_index_max":[-1],"sunrise":["2026-07-05T05:16"],"sunset":["2026-07-04T25:00"]}})";
  const auto partial = refresh(transport, clock);
  assert(partial.windMph.empty() && partial.windFrom == "N" && partial.lowF == "0");
  assert(partial.highF.empty() && partial.uvPeak.empty() && partial.sunrise.empty() && partial.sunset.empty());
  std::cout << "Refresh selects local daily readings, wind, peak UV and daylight across sunset, midnight and DST\n";
  clock.instant = 1796829300;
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

  if (argc == 5) {
    preview(argv[1], morning);
    preview(argv[2], offline);
    preview(argv[3], snow);
    preview(argv[4], summer);
  }
}
