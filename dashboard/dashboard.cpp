#include "dashboard.h"
#include <ArduinoJson.h>
#include <cmath>
#include <cstdio>

namespace coastal {
namespace {
struct Condition { const char* label; Icon icon; };
Condition conditionFor(int code, bool day) {
  switch (code) {
    case 0: return {"Clear", day ? Icon::Sun : Icon::Moon};
    case 1: return {"Mostly clear", day ? Icon::Sun : Icon::Moon};
    case 2: return {"Partly cloudy", Icon::PartlyCloudy};
    case 3: return {"Overcast", Icon::Cloud};
    case 45: case 48: return {"Fog", Icon::Fog};
    case 51: case 53: case 55: return {"Drizzle", Icon::Rain};
    case 56: case 57: return {"Freezing drizzle", Icon::Rain};
    case 61: case 63: case 65: return {"Rain", Icon::Rain};
    case 66: case 67: return {"Freezing rain", Icon::Rain};
    case 71: case 73: case 75: case 77: return {"Snow", Icon::Snow};
    case 80: case 81: case 82: return {"Rain showers", Icon::Rain};
    case 85: case 86: return {"Snow showers", Icon::Snow};
    case 95: case 96: case 99: return {"Thunderstorms", Icon::Thunder};
    default: return {nullptr, Icon::Unavailable};
  }
}

void readComingHours(Dashboard& dashboard, JsonVariantConst response, std::time_t now) {
  const auto hourly = response["hourly"];
  const auto times = hourly["time"].as<JsonArrayConst>();
  const auto units = response["hourly_units"];
  if (!times.size() || units["time"] != "unixtime" || units["temperature_2m"] != "°F") return;
  std::tm today{};
  if (!localtime_r(&now, &today)) return;
  constexpr int easternStandardMidnightUtc = 5 * 3600;
  constexpr int interval = 3 * 3600;
  auto target = now + interval - (now - easternStandardMidnightUtc) % interval;
  for (auto& slot : dashboard.comingHours) {
    std::tm local{};
    if (!localtime_r(&target, &local)) return;
    slot.localTime = std::to_string((local.tm_hour + 11) % 12 + 1) + (local.tm_hour < 12 ? " AM" : " PM");
    if (local.tm_yday != today.tm_yday) {
      char weekday[12];
      if (!std::strftime(weekday, sizeof weekday, "%a ", &local)) return;
      slot.localTime.insert(0, weekday);
    }
    for (size_t index = 0; index < times.size(); ++index) {
      if (!times[index].is<std::time_t>() || times[index] != target) continue;
      const auto temperature = hourly["temperature_2m"][index];
      const auto code = hourly["weather_code"][index];
      const auto day = hourly["is_day"][index];
      if (!temperature.is<double>()) break;
      const double degrees = temperature.as<double>();
      if (!std::isfinite(degrees) || degrees < -999 || degrees > 999) break;
      slot.fahrenheit = std::lround(degrees);
      slot.temperatureAvailable = true;
      if (!code.is<int>() || !day.is<int>() || (day != 0 && day != 1)) break;
      slot.icon = conditionFor(code.as<int>(), day == 1).icon;
      if (slot.icon == Icon::PartlyCloudy && day == 0) slot.icon = Icon::PartlyCloudyNight;
      break;
    }
    target += interval;
  }
}
}
Dashboard refresh(WeatherTransport& transport, Clock& clock) {
  Dashboard dashboard;
  std::time_t updatedAt;
  dashboard.timeAvailable = clock.now(updatedAt);
  if (dashboard.timeAvailable) {
    std::tm local{};
    char date[32], time[16], display[64];
    if (localtime_r(&updatedAt, &local) &&
        std::strftime(date, sizeof date, "%a, %b", &local) &&
        std::strftime(time, sizeof time, "%p", &local)) {
      std::snprintf(display, sizeof display, "Updated %s %d · %d:%02d %s", date, local.tm_mday,
                    (local.tm_hour + 11) % 12 + 1, local.tm_min, time);
      dashboard.localDateTime = display;
    } else {
      dashboard.timeAvailable = false;
    }
  }
  std::string body;
  if (!transport.fetch(body)) return dashboard;
  JsonDocument response;
  if (deserializeJson(response, body)) return dashboard;
  if (dashboard.timeAvailable) readComingHours(dashboard, response, updatedAt);
  const JsonVariantConst temperature = response["current"]["temperature_2m"];
  if (!temperature.is<double>() || response["current_units"]["temperature_2m"] != "°F") return dashboard;
  const double degrees = temperature.as<double>();
  if (!std::isfinite(degrees) || degrees < -999 || degrees > 999) return dashboard;
  const JsonVariantConst code = response["current"]["weather_code"];
  const JsonVariantConst day = response["current"]["is_day"];
  if (!code.is<int>() || !day.is<int>() || (day != 0 && day != 1)) return dashboard;
  const auto condition = conditionFor(code.as<int>(), day == 1);
  if (!condition.label) return dashboard;
  dashboard.fahrenheit = std::lround(degrees);
  dashboard.condition = condition.label;
  dashboard.icon = condition.icon;
  dashboard.weatherAvailable = true;
  return dashboard;
}
}
