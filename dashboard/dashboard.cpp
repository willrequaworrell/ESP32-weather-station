#include "dashboard.h"
#include <ArduinoJson.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

namespace coastal {
namespace {
constexpr int CurrentLifetime = 3600;
constexpr int TideCadence = 6 * 3600;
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

int minutesIntoDate(JsonVariantConst value, JsonVariantConst unit, const char* date,
                    int shiftSeconds = 0) {
  if (unit != "unixtime" || !value.is<std::time_t>()) return -1;
  auto instant = value.as<std::time_t>();
  if (instant < 0 || instant > std::numeric_limits<std::time_t>::max() - shiftSeconds) return -1;
  instant += shiftSeconds;
  std::tm local{};
  char actual[11];
  if (!localtime_r(&instant, &local) || !std::strftime(actual, sizeof actual, "%Y-%m-%d", &local) ||
      std::strcmp(actual, date) != 0) return -1;
  return local.tm_hour * 60 + local.tm_min;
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
  if (!std::strftime(today, sizeof today, "%Y-%m-%d", &local)) return;
  const auto dates = daily["time"].as<JsonArrayConst>();
  for (size_t index = 0; index < dates.size(); ++index) {
    if (minutesIntoDate(dates[index], units["time"], today, 12 * 3600) < 0) continue;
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
          minutesIntoDate(dates[index + 1], units["time"], tomorrow, 12 * 3600) < 0) return;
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
Dashboard projectWeather(const std::string& body, std::time_t now, std::time_t updatedAt) {
  Dashboard dashboard;
  dashboard.timeAvailable = now != 0;
  std::tm local{};
  if (dashboard.timeAvailable) {
    char date[32], time[16], display[64];
    const auto stamp = updatedAt ? updatedAt : now;
    if (localtime_r(&stamp, &local) &&
        std::strftime(date, sizeof date, "%a, %b", &local) &&
        std::strftime(time, sizeof time, "%p", &local)) {
      std::snprintf(display, sizeof display, "%s%s %d · %d:%02d %s", updatedAt ? "Updated " : "", date, local.tm_mday,
                    (local.tm_hour + 11) % 12 + 1, local.tm_min, time);
      dashboard.localDateTime = display;
    } else {
      dashboard.timeAvailable = false;
    }
  }
  if (dashboard.timeAvailable) localtime_r(&now, &local);
  JsonDocument response;
  if (deserializeJson(response, body)) return dashboard;
  if (dashboard.timeAvailable) readComingHours(dashboard, response, now);
  if (dashboard.timeAvailable) readDaily(dashboard, response["daily"], response["daily_units"], local);
  if (now - updatedAt >= CurrentLifetime) return dashboard;
  readWind(dashboard, response["current"], response["current_units"]);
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
bool Dashboard::hasWeather() const {
  for (const auto& slot : comingHours) if (slot.temperatureAvailable) return true;
  return weatherAvailable || !windMph.empty() || !windFrom.empty() || !highF.empty() || !lowF.empty() ||
         !sunrise.empty() || !sunset.empty() || !uvPeak.empty();
}

const char* Dashboard::weatherWarning() const {
  if (weatherStale) return "Weather stale";
  if (weatherPartial) return "Weather partial";
  return weatherAvailable ? "" : "No weather";
}

void DashboardRefresh::Retry::record(bool success, std::time_t now) {
  after = success ? 0 : now + delay;
  delay = success ? Initial : std::min(3600, delay * 2);
}

static bool complete(const Dashboard& data) {
  if (!data.weatherAvailable || data.windMph.empty() || data.windFrom.empty() || data.highF.empty() ||
      data.lowF.empty() || data.sunrise.empty() || data.sunset.empty() || data.uvPeak.empty()) return false;
  for (const auto& slot : data.comingHours)
    if (!slot.temperatureAvailable || slot.icon == Icon::Unavailable) return false;
  return true;
}

void DashboardRefresh::updateWeather(WeatherTransport& transport, std::time_t now) {
  if (weatherRetry.after ? now >= weatherRetry.after : now - weatherAt >= cadence) {
    std::string body;
    if (!transport.fetch(body)) body.clear();
    const auto candidate = projectWeather(body, now, now);
    const bool success = complete(candidate);
    if (success || (candidate.hasWeather() && (now - weatherAt >= CurrentLifetime ||
        !projectWeather(weather, now, weatherAt).weatherAvailable))) {
      weather.swap(body);
      weatherAt = now;
    }
    weatherRetry.record(success, now);
  }
}

void DashboardRefresh::updateTides(TideTransport& tides, std::time_t now) {
  if (now >= tideRetry.after && (now - tideAt >= TideCadence || !window.at(now).now)) {
    auto candidate = readTidePredictions(tides, now);
    const bool success = candidate.at(now).status != TideStatus::Unavailable;
    tideRetry.record(success, now);
    if (success) {
      window = std::move(candidate);
      tideAt = now;
      if (storage) storage->save(window.encode(now));
    }
  }
}

unsigned DashboardRefresh::nextDisplaySeconds() const {
  unsigned seconds = std::min(cadence, 300u);
  for (auto deadline : {weatherAt + std::time_t(cadence), tideAt + TideCadence, weatherRetry.after, tideRetry.after})
    if (deadline > lastClock) seconds = std::min(seconds, unsigned(deadline - lastClock));
  return seconds;
}

Dashboard DashboardRefresh::update(WeatherTransport& transport, Clock& clock, TideTransport& tides, bool online) {
  std::time_t now;
  if (!clock.now(now)) return {};
  if (now < lastClock) *this = DashboardRefresh(cadence, storage);
  if (!lastClock && storage) tideAt = window.restore(storage->load(), now);
  lastClock = now;
  if (online) {
    updateWeather(transport, now);
    updateTides(tides, now);
  }
  if (!clock.now(now) || now < lastClock) return {};
  auto result = projectWeather(weather, now, weatherAt);
  if (result.hasWeather()) {
    result.weatherStale = now - weatherAt >= cadence;
    result.weatherPartial = !complete(result);
  } else result = projectWeather({}, now, 0);
  result.tide = window.at(now);
  result.tideStale = result.tide.now && now - tideAt >= TideCadence;
  return result;
}
}
