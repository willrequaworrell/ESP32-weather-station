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
  assert(refresh(transport, clock).comingHours.front().localTime.empty());
  const auto currentJsonOpen = transport.body.substr(0, transport.body.size() - 1);
  auto forecast = [&](const std::string& times, const std::string& daylight) {
    return currentJsonOpen + R"(,"hourly_units":{"temperature_2m":"°F","time":"unixtime"},
    "hourly":{"time":[)" + times + R"(],"temperature_2m":[38,41.7,40,35,32,30],
    "weather_code":[2,2,3,0,0,0],"is_day":[)" + daylight + "]}}";
  };
  transport.body = forecast("1796832000,1796835600,1796846400,1796857200,1796868000,1796878800", "1,1,1,0,0,0");
  const auto dashboard = refresh(transport, clock);
  assert(dashboard.comingHours.size() == 4);
  assert(dashboard.comingHours[0].localTime == "12 PM" && dashboard.comingHours[0].fahrenheit == 42);
  assert(dashboard.comingHours[1].icon == Icon::Cloud);
  assert(dashboard.comingHours[3].localTime == "9 PM" && dashboard.comingHours[3].icon == Icon::Moon);
  clock.instant = 1796835600;
  const auto rolled = refresh(transport, clock);
  assert(rolled.comingHours[0].localTime == "3 PM");
  assert(rolled.comingHours[3].localTime == "Thu 12 AM");
  clock.instant = 1798768799;
  const auto morningBody = transport.body;
  transport.body = forecast("1798765200,1798768800,1798779600,1798790400,1798801200,1798812000", "0,0,0,0,0,0");
  const auto lateForecast = refresh(transport, clock);
  assert(lateForecast.comingHours[0].localTime == "9 PM");
  assert(lateForecast.comingHours[0].icon == Icon::PartlyCloudyNight);
  assert(lateForecast.comingHours[1].localTime == "Fri 12 AM");
  assert(lateForecast.comingHours[3].localTime == "Fri 6 AM" && lateForecast.comingHours[3].fahrenheit == 32);
  transport.body = morningBody;
  clock.instant = 1796829300;
  transport.body.replace(transport.body.find("41.7"), 4, "null");
  const auto partialForecast = refresh(transport, clock);
  assert(partialForecast.weatherAvailable && partialForecast.comingHours[0].icon == Icon::Unavailable);
  assert(partialForecast.comingHours[1].fahrenheit == 40);
  transport.body = morningBody;
  transport.body.replace(transport.body.rfind("°F"), 3, "°C");
  const auto wrongUnits = refresh(transport, clock);
  assert(wrongUnits.weatherAvailable && wrongUnits.comingHours.front().localTime.empty());
  transport.body = morningBody;
  transport.body.replace(transport.body.find("1796835600"), 10, "null");
  assert(refresh(transport, clock).comingHours.front().icon == Icon::Unavailable);
  transport.body = morningBody;
  clock.available = false;
  assert(refresh(transport, clock).comingHours.front().localTime.empty());
  clock.available = true;
  transport.body.replace(transport.body.find("2,2,3"), 5, "2,999,3");
  const auto unknown = refresh(transport, clock);
  assert(unknown.comingHours.front().temperatureAvailable && unknown.comingHours.front().icon == Icon::Unavailable);
  transport.body = morningBody;
  assert(refresh(transport, clock).comingHours[0].icon == Icon::PartlyCloudy);
  transport.body = forecast("1772946000,1772956800,1772967600,1772978400,1772989200", "0,0,1,1,1");
  clock.instant = 1772946000;
  assert(refresh(transport, clock).comingHours[0].localTime == "4 AM");
  clock.instant = 1772953200;
  assert(refresh(transport, clock).comingHours[0].fahrenheit == 42);
  clock.instant = 1773028800;
  assert(refresh(transport, clock).comingHours[0].localTime == "1 AM");
  transport.body = forecast("1793509200,1793520000,1793530800,1793541600,1793552400", "0,0,0,1,1");
  for (auto instant : {1793509200, 1793512800}) {
    clock.instant = instant;
    const auto fall = refresh(transport, clock);
    assert(fall.comingHours[0].localTime == "3 AM" && fall.comingHours[1].fahrenheit == 40);
  }
  clock.instant = 1796829300;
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
    "daily_units":{"time":"unixtime","temperature_2m_max":"°F","temperature_2m_min":"°F",
                   "uv_index_max":"","sunrise":"unixtime","sunset":"unixtime"},
    "daily":{"time":[1796792400,1796878800],"temperature_2m_max":[42.8,39],"temperature_2m_min":[30.3,22],
             "uv_index_max":[2,1],"sunrise":[1796817720,1796904180],
             "sunset":[1796850960,1796937420]}})";
  transport.body = winter.substr(0, winter.size() - 1) + morningBody.substr(currentJsonOpen.size());
  const auto morning = refresh(transport, clock);
  assert(morning.weatherAvailable && morning.windFrom == "NW" && morning.comingHours[0].fahrenheit == 42);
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
  transport.body = R"({"daily_units":{"time":"unixtime","sunrise":"unixtime","sunset":"unixtime"},
    "daily":{"time":[1793419200,1793505600],"sunrise":[null,1793531820],
             "sunset":[1793482920,1793569260]}})";
  const auto fall = refresh(transport, clock);
  assert(fall.sunriseTomorrow && fall.sunrise == "6:17 AM" && fall.sunset == "5:42 PM");
  for (auto instant : {1793512740, 1793512800}) {
    clock.instant = instant;
    const auto repeatedHour = refresh(transport, clock);
    assert(!repeatedHour.sunriseTomorrow && repeatedHour.sunrise == "6:17 AM" && repeatedHour.sunset == "4:41 PM");
  }
  transport.body = R"({"daily_units":{"time":"unixtime","sunrise":"unixtime","sunset":"unixtime"},
    "daily":{"time":[1772859600,1772946000],"sunrise":[null,1772968080],
             "sunset":[1772923320,null]}})";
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
    "daily_units":{"time":"unixtime","temperature_2m_max":"°F","temperature_2m_min":"°F",
                   "uv_index_max":"","sunrise":"unixtime","sunset":"unixtime"},
    "daily":{"time":[1783137600,1783224000],"temperature_2m_max":[106],"temperature_2m_min":[75],
             "uv_index_max":[9.8],"sunrise":[1783156500,1783242960],"sunset":[1783210920]}})";
  const auto summer = refresh(transport, clock);
  assert(summer.sunriseTomorrow && summer.sunrise == "5:16 AM" && summer.sunset == "8:22 PM");
  assert(summer.uvPeak == "10 · Very high" && summer.windFrom == "NNW");
  transport.body = R"({"current_units":{"wind_speed_10m":"km/h","wind_direction_10m":"°"},
    "current":{"wind_speed_10m":10,"wind_direction_10m":360},
    "daily_units":{"time":"unixtime","temperature_2m_max":"°C","temperature_2m_min":"°F",
                   "uv_index_max":"","sunrise":"unixtime","sunset":"unixtime"},
    "daily":{"time":[1783137600],"temperature_2m_max":[40],"temperature_2m_min":[0],
             "uv_index_max":[-1],"sunrise":[1783242960],"sunset":["invalid"]}})";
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

  if (argc == 7) {
    preview(argv[1], morning);
    preview(argv[2], offline);
    preview(argv[3], snow);
    preview(argv[4], lateForecast);
    preview(argv[5], partialForecast);
    preview(argv[6], summer);
  }
}
