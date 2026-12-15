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
}
Dashboard refresh(WeatherTransport& transport, Clock& clock, TideTransport* tides) {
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
  if (dashboard.timeAvailable && tides) dashboard.tide = readTidePredictions(*tides, updatedAt);
  std::string body;
  if (!transport.fetch(body)) return dashboard;
  JsonDocument response;
  if (deserializeJson(response, body)) return dashboard;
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
