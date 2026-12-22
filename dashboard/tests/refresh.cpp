#include "dashboard.h"
#include "recovery.h"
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
  void stamp(std::time_t instant) {
    const auto units = body.find("\"current_units\":{");
    const auto values = body.find("\"current\":{");
    if (units == std::string::npos || values == std::string::npos) return;
    body.insert(values + sizeof("\"current\":{") - 1, "\"time\":" + std::to_string(instant) + ",");
    body.insert(units + sizeof("\"current_units\":{") - 1, "\"time\":\"unixtime\",");
  }
};
struct FixtureClock : Clock {
  bool available = true;
  std::time_t instant = 1796829300;
  bool now(std::time_t& result) override { result = instant; return available; }
};

struct SimulatedResponse {
  uint32_t tick = 0;
  uint32_t now() const { return tick; }
  void wait() { tick += 10; }
  bool receive(uint32_t readyAt) {
    const auto start = tick;
    return withinDeadline(*this, 100, [&] {
      return tick - start >= readyAt ? Poll::Done : Poll::Pending;
    });
  }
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

Dashboard refresh(FixtureTransport& transport, Clock& clock, TideTransport* tides = nullptr) {
  FixtureTides unavailable;
  unavailable.fail = "interval";
  const auto originalBody = transport.body;
  std::time_t instant;
  if (clock.now(instant)) transport.stamp(instant);
  auto result = DashboardRefresh(300).update(transport, clock, tides ? *tides : unavailable, true);
  transport.body = originalBody;
  return result;
}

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
  struct StalledWeather : FixtureTransport {
    SimulatedResponse response;
    bool fetch(std::string& result) override {
      return response.receive(200) && FixtureTransport::fetch(result);
    }
  } stalledWeather;
  struct SlowTides : FixtureTides {
    SimulatedResponse response;
    bool fetch(const std::string& url, std::string& body) override {
      return response.receive(80) && FixtureTides::fetch(url, body);
    }
  } slowTides;
  const auto weatherStalled = refresh(stalledWeather, tideClock, &slowTides);
  assert(!weatherStalled.weatherAvailable && weatherStalled.tide.status == TideStatus::Rising);
  assert(stalledWeather.response.tick == 100 && slowTides.response.tick == 160);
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
  assert(!refresh(transport, clock).comingHours.front().temperatureAvailable);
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
  assert(partialForecast.weatherAvailable && !partialForecast.comingHours[0].temperatureAvailable &&
         partialForecast.comingHours[0].icon != Icon::Unavailable);
  assert(partialForecast.comingHours[1].fahrenheit == 40);
  transport.body = morningBody;
  transport.body.replace(transport.body.rfind("°F"), 3, "°C");
  const auto wrongUnits = refresh(transport, clock);
  assert(wrongUnits.weatherAvailable && !wrongUnits.comingHours.front().temperatureAvailable &&
         wrongUnits.comingHours.front().icon != Icon::Unavailable);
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
                   "moon_phase":"fraction","uv_index_max":"","sunrise":"unixtime","sunset":"unixtime"},
    "daily":{"time":[1796792400,1796878800],"temperature_2m_max":[42.8,39],"temperature_2m_min":[30.3,22],
             "moon_phase":[0,0.25],"uv_index_max":[2,1],"sunrise":[1796817720,1796904180],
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
  assert(!evening.sunriseTomorrow && evening.sunrise == "7:02 AM" && evening.sunset == "4:16 PM");
  assert(evening.highF == "43" && evening.lowF == "30" && evening.uvPeak == "2 · Low");
  clock.instant = 1796878799;
  assert(refresh(transport, clock).moonPhase == 0);
  clock.instant = 1796878800;
  const auto midnight = refresh(transport, clock);
  assert(midnight.moonPhase == 0.25);
  for (const auto value : {"[]", "[0,null]", "[0,\"0.5\"]", "[0,-0.1]", "[0,50]"}) {
    transport.body = winter;
    transport.body.replace(winter.find("[0,0.25]"), 8, value);
    const auto invalid = refresh(transport, clock);
    assert(invalid.moonPhase < 0 && invalid.highF == "39" && invalid.sunset == "4:17 PM");
  }
  transport.body = winter;
  transport.body.replace(winter.find("fraction"), 8, "%");
  assert(refresh(transport, clock).moonPhase < 0);
  transport.body = winter;
  assert(!midnight.sunriseTomorrow && midnight.sunrise == "7:03 AM" && midnight.sunset == "4:17 PM");
  assert(midnight.highF == "39" && midnight.lowF == "22" && midnight.uvPeak == "1 · Low");
  clock.available = false;
  const auto unsynced = refresh(transport, clock);
  assert(unsynced.sunrise.empty() && unsynced.sunset.empty() && unsynced.highF.empty() && unsynced.uvPeak.empty());
  assert(unsynced.windFrom.empty());
  clock.available = true;
  clock.instant = 1793504700;
  transport.body = R"({"daily_units":{"time":"unixtime","sunrise":"unixtime","sunset":"unixtime"},
    "daily":{"time":[1793419200,1793505600],"sunrise":[null,1793531820],
             "sunset":[1793482920,1793569260]}})";
  const auto fall = refresh(transport, clock);
  assert(!fall.sunriseTomorrow && fall.sunrise.empty() && fall.sunset == "5:42 PM");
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
  assert(!spring.sunriseTomorrow && spring.sunrise.empty());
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
  assert(!summer.sunriseTomorrow && summer.sunrise == "5:15 AM" && summer.sunset == "8:22 PM");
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
  assert(offline.localDateTime == "Wed, Dec 9 · 10:15 AM");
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
  assert(refresh(transport, clock).weatherAvailable && refresh(transport, clock).condition.empty());
  std::cout << "Refresh recovers and maps supported weather codes only\n";

  transport.body = R"({"current_units":{"temperature_2m":"°C"},"current":{"temperature_2m":20,"weather_code":0,"is_day":1}})";
  assert(!refresh(transport, clock).weatherAvailable);
  transport.body = R"({"current_units":{"temperature_2m":"°F"},"current":{"temperature_2m":20,"weather_code":0}})";
  assert(refresh(transport, clock).condition == "Clear" && refresh(transport, clock).icon == Icon::Unavailable);
  transport.body = R"({"current_units":{"temperature_2m":"°F"},"current":{"temperature_2m":20,"weather_code":0,"is_day":0}})";
  assert(refresh(transport, clock).icon == Icon::Moon);
  clock.available = false;
  const auto withoutTime = refresh(transport, clock);
  assert(!withoutTime.weatherAvailable && !withoutTime.timeAvailable);
  assert(withoutTime.localDateTime == "Time unavailable");
  clock.available = true;
  clock.instant = 1783224300;
  assert(refresh(transport, clock).localDateTime == "Updated Sun, Jul 5 · 12:05 AM");
  clock.instant = 1793512740;
  assert(refresh(transport, clock).localDateTime == "Updated Sun, Nov 1 · 1:59 AM");
  clock.instant = 1793512800;
  assert(refresh(transport, clock).localDateTime == "Updated Sun, Nov 1 · 1:00 AM");
  std::cout << "Refresh rejects wrong units, maps night, and handles midnight and DST\n";

  tideClock.available = true;
  tideClock.instant = 1793546100;
  {
    DashboardRefresh freshness(300);
    transport.body = R"({"current_units":{"time":"unixtime","temperature_2m":"°F"},
      "current":{"time":1793544300,"temperature_2m":51,"weather_code":2,"is_day":1}})";
    --tideClock.instant;
    const auto fresh = freshness.update(transport, tideClock, tides, true);
    assert(fresh.weatherAvailable && !fresh.weatherDelayed);
    assert(freshness.weatherLastUpdate() == 0);
    assert(freshness.nextDisplaySeconds() == 1);
    ++tideClock.instant;
    const auto delayed = freshness.update(transport, tideClock, tides, true);
    assert(delayed.weatherAvailable && delayed.weatherDelayed);
    tideClock.instant += 1799;
    const auto repeated = freshness.update(transport, tideClock, tides, true);
    assert(repeated.weatherAvailable && repeated.weatherDelayed && repeated.localDateTime != fresh.localDateTime);
    ++tideClock.instant;
    const auto expiredReport = freshness.update(transport, tideClock, tides, true);
    assert(!expiredReport.weatherAvailable && expiredReport.weatherExpired && expiredReport.condition.empty());
    tideClock.instant -= 1800;
  }
  {
    DashboardRefresh partial(300);
    const auto start = tideClock.instant;
    transport = FixtureTransport{};
    transport.stamp(start);
    assert(partial.update(transport, tideClock, tides, true).weatherAvailable);
    tideClock.instant += 1800;
    transport.body = R"({"current_units":{"time":"unixtime","temperature_2m":"°F"},
      "current":{"time":1793547900,"temperature_2m":null,"weather_code":0,"is_day":1}})";
    const auto mixed = partial.update(transport, tideClock, tides, true);
    assert(mixed.weatherAvailable && mixed.weatherDelayed && mixed.condition != "");
    tideClock.instant += 1800;
    const auto expired = partial.update(transport, tideClock, tides, false);
    assert(!expired.weatherAvailable && !expired.condition.empty());
    tideClock.available = false;
    const auto lost = partial.update(transport, tideClock, tides, true);
    assert(!lost.timeAvailable && lost.condition.empty() && !lost.tide.now);
    tideClock.available = true;
    tideClock.instant = start - 1;
    assert(!DashboardRefresh(300).update(transport, tideClock, tides, true).hasWeather());
    assert(!partial.update(transport, tideClock, tides, true).hasWeather());
    tideClock.instant = start + 7200;
    assert(!partial.update(transport, tideClock, tides, false).hasWeather());
    transport.body = R"({"current_units":{"time":"unixtime","temperature_2m":"°F"},
      "current":{"time":"1793553300","temperature_2m":51,"weather_code":2,"is_day":1}})";
    assert(!DashboardRefresh(300).update(transport, tideClock, tides, true).hasWeather());
    tideClock.instant = start;
  }
  {
    DashboardRefresh midnight(300);
    transport.body = R"({"daily_units":{"time":"unixtime","temperature_2m_max":"°F",
      "temperature_2m_min":"°F","moon_phase":"fraction","sunrise":"unixtime","sunset":"unixtime"},
      "daily":{"time":[1793505600,1793595600],"temperature_2m_max":[56,48],"temperature_2m_min":[42,39],
      "moon_phase":[0.17,0.25],"sunrise":[1793531820,1793618220],"sunset":[1793569260,1793655660]}})";
    tideClock.instant = 1793595599;
    const auto before = midnight.update(transport, tideClock, tides, true);
    assert(before.highF == "56" && before.moonPhase > .169 && before.moonPhase < .171);
    ++tideClock.instant;
    const auto after = midnight.update(transport, tideClock, tides, false);
    assert(after.highF == "48" && after.lowF == "39" && after.moonPhase == 0.25);
    assert(!after.sunrise.empty() && !after.sunset.empty());
    tideClock.instant = 1793546100;
  }
  transport.body = R"({
    "current_units":{"temperature_2m":"°F","wind_speed_10m":"mp/h","wind_direction_10m":"°"},
    "current":{"temperature_2m":51,"weather_code":2,"is_day":1,"wind_speed_10m":13,"wind_direction_10m":315},
    "daily_units":{"time":"unixtime","temperature_2m_max":"°F","temperature_2m_min":"°F",
                   "moon_phase":"fraction","uv_index_max":"","sunrise":"unixtime","sunset":"unixtime"},
    "daily":{"time":[1793505600],"temperature_2m_max":[56],"temperature_2m_min":[42],
             "moon_phase":[0.17],"uv_index_max":[3],"sunrise":[1793531820],"sunset":[1793569260]},
    "hourly_units":{"temperature_2m":"°F","time":"unixtime"},
    "hourly":{"time":[1793552400,1793563200,1793574000,1793584800],"temperature_2m":[55,56,50,46],
              "weather_code":[2,0,3,0],"is_day":[1,1,0,0]}})";
  const auto combined = refresh(transport, tideClock, &tides);
  transport.stamp(tideClock.instant);
  assert(combined.weatherAvailable && combined.highF == "56" && combined.windFrom == "NW");
  assert(combined.sunrise == "6:17 AM" && combined.uvPeak == "3 · Moderate");
  assert(combined.comingHours.back().fahrenheit == 46 && combined.tide.nextHigh == "12:35 PM");

  DashboardRefresh station(300);
  const auto first = station.update(transport, tideClock, tides, true);
  transport.available = false;
  tideClock.instant += 300;
  const auto timeout = station.update(transport, tideClock, tides, true);
  assert(timeout.weatherAvailable && timeout.fahrenheit == 51 && !timeout.weatherDelayed);
  assert(timeout.localDateTime == first.localDateTime && timeout.tide.now == tideClock.instant);
  transport.available = true;
  tides.corrupt = "truncated";
  tideClock.instant += 6 * 3600;
  const auto tideFailure = station.update(transport, tideClock, tides, true);
  assert(!tideFailure.weatherDelayed && tideFailure.tideStale);
  assert(tideFailure.tide.now == tideClock.instant && tideFailure.tide.nextHigh != first.tide.nextHigh);
  tides.corrupt.clear();
  tideClock.instant += 300;
  assert(!station.update(transport, tideClock, tides, true).tideStale);

  DashboardRefresh outage(300);
  tideClock.instant = 1793546100;
  const auto missing = outage.update(transport, tideClock, tides, false);
  assert(!missing.weatherAvailable && missing.localDateTime == "Sun, Nov 1 · 10:15 AM");
  assert(outage.update(transport, tideClock, tides, true).weatherAvailable);
  tideClock.instant += 7200;
  const auto expired = outage.update(transport, tideClock, tides, false);
  assert(!expired.weatherAvailable && expired.windFrom.empty() && expired.weatherExpired);
  assert(expired.comingHours.front().fahrenheit == 56 && expired.highF == "56");
  tideClock.instant += 12 * 3600;
  const auto nextDay = outage.update(transport, tideClock, tides, false);
  assert(nextDay.highF.empty() && nextDay.sunset.empty() && !nextDay.comingHours.front().temperatureAvailable);
  assert(!nextDay.weatherDelayed && nextDay.tide.status == TideStatus::Unavailable);

  DashboardRefresh retry(300);
  tideClock.instant = 1793546100;
  auto valid = transport.body;
  retry.update(transport, tideClock, tides, true);
  transport.body = FixtureTransport{}.body;
  tideClock.instant += 300;
  const auto incomplete = retry.update(transport, tideClock, tides, true);
  assert(!incomplete.weatherDelayed && incomplete.highF == "56");
  transport.body = "{";
  tideClock.instant += 300;
  assert(!retry.update(transport, tideClock, tides, true).weatherDelayed);
  transport.body = valid;
  tideClock.instant += 300;
  assert(!retry.update(transport, tideClock, tides, true).weatherDelayed);
  tideClock.instant += 300;
  assert(!retry.update(transport, tideClock, tides, true).weatherDelayed);

  tideClock.instant = 1793546100;
  DashboardRefresh reverse(300);
  tides.fail = "hilo";
  const auto tideFirst = reverse.update(transport, tideClock, tides, true);
  assert(tideFirst.weatherAvailable && !tideFirst.tide.now);
  transport.available = false;
  tideClock.instant += 300;
  const auto both = reverse.update(transport, tideClock, tides, true);
  assert(!both.weatherDelayed && !both.tide.now);
  tides.fail.clear();
  tideClock.instant += 600;
  const auto tideBack = reverse.update(transport, tideClock, tides, true);
  assert(!tideBack.weatherDelayed && tideBack.tide.now);
  transport.available = true;
  tideClock.instant += 600;
  assert(!reverse.update(transport, tideClock, tides, true).weatherDelayed);

  DashboardRefresh backoff(300);
  tideClock.instant = 1793546100;
  for (int wait : {300, 600, 1200, 2400, 3600, 3600}) {
    transport.available = false;
    assert(!backoff.update(transport, tideClock, tides, true).weatherAvailable);
    tideClock.instant += wait - 1;
    transport.available = true;
    assert(!backoff.update(transport, tideClock, tides, true).weatherAvailable);
    ++tideClock.instant;
  }
  assert(!backoff.update(transport, tideClock, tides, false).weatherAvailable);
  transport.body = FixtureTransport{}.body;
  transport.stamp(tideClock.instant);
  assert(backoff.update(transport, tideClock, tides, true).weatherAvailable);

  tideClock.instant = 1793546100;
  transport.body = valid;
  transport.body.replace(valid.find(":51,"), 3, ":null");
  const auto startup = DashboardRefresh(300).update(transport, tideClock, tides, true);
  assert(!startup.weatherAvailable && startup.weatherPartial && startup.highF == "56" && startup.windFrom == "NW");
  transport.body = valid;

  DashboardRefresh custom(420);
  custom.update(transport, tideClock, tides, true);
  assert(custom.nextDisplaySeconds() == 300);
  tideClock.instant += 298;
  custom.update(transport, tideClock, tides, true);
  assert(custom.nextDisplaySeconds() == 122);
  tideClock.instant += 122;
  transport.available = false;
  assert(!custom.update(transport, tideClock, tides, true).weatherDelayed);
  assert(custom.weatherRetrySeconds() == 300);
  transport.available = true;

  struct Memory : TideStorage {
    std::string bytes;
    std::string load() override { return bytes; }
    void save(const std::string& data) override { bytes = data; }
  } memory;
  DashboardRefresh(300, &memory).update(transport, tideClock, tides, true);
  DashboardRefresh reboot(300, &memory);
  tideClock.available = false;
  assert(!reboot.update(transport, tideClock, tides, true).tide.now);
  tideClock.available = true;
  tideClock.instant += 60;
  const auto restored = reboot.update(transport, tideClock, tides, false);
  assert(restored.tide.now == tideClock.instant && !restored.weatherAvailable);
  tideClock.instant -= 120;
  assert(!DashboardRefresh(300, &memory).update(transport, tideClock, tides, false).tide.now);
  tideClock.instant += 86400;
  assert(!DashboardRefresh(300, &memory).update(transport, tideClock, tides, false).tide.now);
  tideClock.instant -= 86000;
  memory.bytes.resize(12);
  assert(!DashboardRefresh(300, &memory).update(transport, tideClock, tides, false).tide.now);

  Bitmap normal, degraded;
  renderDashboard(normal, first, "Fixture");
  renderDashboard(degraded, expired, "Fixture");
  bool warning = false;
  for (int row = 0; row < 26; ++row) {
    for (int column = 36; column < 63; ++column) {
      assert(!normal[row * Width / 8 + column]);
      warning |= degraded[row * Width / 8 + column] != 0;
    }
  }
  assert(warning);
  std::cout << "Dashboard retains, expires and recovers independent caches; normal header is clear\n";
  assert(combined.moonPhase > .169 && combined.moonPhase < .171);
  auto frame = combined;
  Bitmap image;
  auto ink = [&](int x, int y) { return (image[(y * Width + x) / 8] & (128 >> (x % 8))) != 0; };
  DiagnosticsRows diagnosticRows;
  diagnosticRows.fill("Uptime 1 min");
  renderDiagnostics(image, diagnosticRows);
  auto hasContrast = [&](int left, int right, int top, int bottom) {
    for (int y = top; y < bottom; ++y)
      for (int x = left; x < right; ++x)
        if (ink(x, y) != ink(left, top)) return true;
    return false;
  };
  assert(hasContrast(0, Width / 2, 0, 37));
  assert(hasContrast(Width / 2, Width, 0, 37));
  for (size_t row = 0; row < diagnosticRows.size(); ++row)
    assert(hasContrast(0, Width, 40 + 24 * row, 64 + 24 * row));
  for (double phase : {0., .125, .17, .25, .375, .5, .625, .75, .875, 1.}) {
    frame.moonPhase = phase;
    renderDashboard(image, frame, "Fixture");
    assert(ink(728, 246) && ink(758, 246) && !ink(727, 246) && !ink(759, 246));
    assert(ink(731, 246) == (phase < .5 || phase == 1));
    assert(ink(755, 246) == (phase > .5 || phase == 0));
    assert(ink(744, 246) == (phase < .25 || phase >= .75));
    assert(ink(752, 246) == (phase <= .125 || phase >= .75));
  }
  frame.moonPhase = Dashboard::MissingMoonPhase;
  renderDashboard(image, frame, "Fixture");
  assert(!ink(728, 246) && !ink(758, 246));
  assert(ink(743, 246));
  for (int col = 421; col < Width; ++col) assert(!ink(col, Height - 1));
  for (int row = 36; row < 60; ++row)
    for (int col = 303; col < 550; ++col) assert(!ink(col, row));
  for (int center : {63, 165, 267, 369}) {
    bool time = false, reading = false;
    for (int col = center - 18; col < center + 18; ++col) {
      time |= ink(col, 219);
      reading |= ink(col, 240);
    }
    assert(time && reading);
  }
  if (argc == 14) {
    preview(argv[1], combined);
    preview(argv[2], offline);
    preview(argv[3], snow);
    preview(argv[4], lateForecast);
    preview(argv[5], partialForecast);
    preview(argv[6], summer);
    preview(argv[7], rising);
    preview(argv[8], falling);
    preview(argv[9], crossing);
    preview(argv[10], expired);
    preview(argv[11], tideFailure);
    preview(argv[12], expired);
    preview(argv[13], Dashboard{});
  }
}
