#include "dashboard.h"
#include <ArduinoJson.h>
#include <cmath>
#include <cstdio>

namespace coastal {
namespace {
bool inRange(JsonVariantConst value, double minimum, double maximum) {
  return value.is<double>() && value.as<double>() >= minimum && value.as<double>() <= maximum;
}

void readWind(Dashboard& dashboard, JsonVariantConst current, JsonVariantConst units) {
  const auto speed = current["wind_speed_10m"];
  if (units["wind_speed_10m"] == "mp/h" && inRange(speed, 0, 999))
    dashboard.windMph = std::to_string(std::lround(speed.as<double>()));
  const auto direction = current["wind_direction_10m"];
  if (units["wind_direction_10m"] == "°" && inRange(direction, 0, 360)) {
    static const char* const compass[] = {"N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
                                          "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"};
    dashboard.windFrom = compass[std::lround(direction.as<double>() / 22.5) % 16];
  }
}

std::string dailyTemperature(JsonVariantConst value, JsonVariantConst unit) {
  if (unit != "°F" || !inRange(value, -999, 999)) return {};
  return std::to_string(std::lround(value.as<double>()));
}

const char* uvRisk(int peak) {
  if (peak < 3) return "Low";
  if (peak < 6) return "Moderate";
  if (peak < 8) return "High";
  return peak < 11 ? "Very high" : "Extreme";
}

int minutesIntoDate(JsonVariantConst value, JsonVariantConst unit, const char* date) {
  if (unit != "iso8601" || !value.is<const char*>()) return -1;
  const std::string stamp = value.as<std::string>();
  if (stamp.size() != 16 || stamp.compare(0, 10, date) || stamp[10] != 'T' || stamp[13] != ':') return -1;
  for (int pos : {11, 12, 14, 15}) if (stamp[pos] < '0' || stamp[pos] > '9') return -1;
  const int hour = (stamp[11] - '0') * 10 + stamp[12] - '0';
  const int minute = (stamp[14] - '0') * 10 + stamp[15] - '0';
  return hour < 24 && minute < 60 ? hour * 60 + minute : -1;
}

std::string daylightTime(int minutes) {
  if (minutes < 0) return {};
  char text[16];
  std::snprintf(text, sizeof text, "%d:%02d %s", (minutes / 60 + 11) % 12 + 1,
                minutes % 60, minutes < 720 ? "AM" : "PM");
  return text;
}

void readDaily(Dashboard& dashboard, JsonVariantConst daily, JsonVariantConst units, std::tm local) {
  char today[11];
  if (units["time"] != "iso8601" || !std::strftime(today, sizeof today, "%Y-%m-%d", &local)) return;
  const auto dates = daily["time"].as<JsonArrayConst>();
  for (size_t index = 0; index < dates.size(); ++index) {
    if (dates[index] != today) continue;
    dashboard.highF = dailyTemperature(daily["temperature_2m_max"][index], units["temperature_2m_max"]);
    dashboard.lowF = dailyTemperature(daily["temperature_2m_min"][index], units["temperature_2m_min"]);
    const auto uv = daily["uv_index_max"][index];
    if (units["uv_index_max"] == "" && inRange(uv, 0, 99)) {
      const int peak = std::lround(uv.as<double>());
      dashboard.uvPeak = std::to_string(peak) + " · " + uvRisk(peak);
    }
    const int sunset = minutesIntoDate(daily["sunset"][index], units["sunset"], today);
    dashboard.sunset = daylightTime(sunset);
    if (sunset >= 0 && local.tm_hour * 60 + local.tm_min >= sunset) {
      dashboard.sunriseTomorrow = true;
      ++local.tm_mday;
      local.tm_isdst = -1;
      char tomorrow[11];
      if (std::mktime(&local) == -1 || !std::strftime(tomorrow, sizeof tomorrow, "%Y-%m-%d", &local) ||
          dates[index + 1] != tomorrow) return;
      dashboard.sunrise = daylightTime(minutesIntoDate(daily["sunrise"][index + 1], units["sunrise"], tomorrow));
    } else {
      dashboard.sunrise = daylightTime(minutesIntoDate(daily["sunrise"][index], units["sunrise"], today));
    }
    return;
  }
}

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
}
Dashboard refresh(WeatherTransport& transport, Clock& clock) {
  Dashboard dashboard;
  std::time_t updatedAt;
  dashboard.timeAvailable = clock.now(updatedAt);
  std::tm local{};
  if (dashboard.timeAvailable) {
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
  readWind(dashboard, response["current"], response["current_units"]);
  if (dashboard.timeAvailable) readDaily(dashboard, response["daily"], response["daily_units"], local);
  const JsonVariantConst temperature = response["current"]["temperature_2m"];
  if (!inRange(temperature, -999, 999) || response["current_units"]["temperature_2m"] != "°F") return dashboard;
  const double degrees = temperature.as<double>();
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
