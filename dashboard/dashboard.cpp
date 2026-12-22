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
constexpr int CurrentDelay = 1800;
constexpr int ForecastInterval = 3 * 3600;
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

std::string localDate(std::time_t instant) {
  std::tm local{};
  char date[11];
  return localtime_r(&instant, &local) && std::strftime(date, sizeof date, "%Y-%m-%d", &local) ? date : "";
}

bool readDaily(Dashboard& dashboard, JsonVariantConst daily, JsonVariantConst units,
               size_t index, const char* today) {
    const auto high = dailyTemperature(daily["temperature_2m_max"][index], units["temperature_2m_max"]);
    const auto low = dailyTemperature(daily["temperature_2m_min"][index], units["temperature_2m_min"]);
    if (!high.empty()) dashboard.highF = high;
    if (!low.empty()) dashboard.lowF = low;
    const auto uv = daily["uv_index_max"][index];
    if (units["uv_index_max"] == "" && inRange(uv, 0, 99)) {
      const int peak = std::lround(uv.as<double>());
      dashboard.uvPeak = std::to_string(peak) + " · " + uvRisk(peak);
    }
    const auto sunrise = daylightTime(minutesIntoDate(daily["sunrise"][index], units["sunrise"], today));
    const auto sunset = daylightTime(minutesIntoDate(daily["sunset"][index], units["sunset"], today));
    if (!sunrise.empty()) dashboard.sunrise = sunrise;
    if (!sunset.empty()) dashboard.sunset = sunset;
    const auto phase = daily["moon_phase"][index];
    if (units["moon_phase"] == "fraction" && inRange(phase, 0, 1)) dashboard.moonPhase = phase.as<double>();
    return !high.empty() || !low.empty() || !sunrise.empty() || !sunset.empty() ||
           (units["uv_index_max"] == "" && inRange(uv, 0, 99)) ||
           (units["moon_phase"] == "fraction" && inRange(phase, 0, 1));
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

std::time_t nextForecast(std::time_t now) {
  constexpr int easternStandardMidnightUtc = 5 * 3600;
  return now + ForecastInterval - (now - easternStandardMidnightUtc) % ForecastInterval;
}

void projectComingHours(Dashboard& dashboard, const std::map<std::time_t, ForecastSlot>& hourly,
                        std::time_t now) {
  std::tm today{};
  if (!localtime_r(&now, &today)) return;
  auto target = nextForecast(now);
  for (auto& slot : dashboard.comingHours) {
    std::tm local{};
    if (!localtime_r(&target, &local)) return;
    const auto found = hourly.find(target);
    if (found != hourly.end()) slot = found->second;
    slot.localTime = std::to_string((local.tm_hour + 11) % 12 + 1) + (local.tm_hour < 12 ? " AM" : " PM");
    if (local.tm_yday != today.tm_yday) {
      char weekday[12];
      if (!std::strftime(weekday, sizeof weekday, "%a ", &local)) return;
      slot.localTime.insert(0, weekday);
    }
    target += ForecastInterval;
  }
}

Condition readCondition(JsonVariantConst code, JsonVariantConst day) {
  if (!code.is<int>()) return {nullptr, Icon::Unavailable};
  auto condition = conditionFor(code.as<int>(), day == 1);
  if (condition.icon == Icon::Moon || condition.icon == Icon::Sun || condition.icon == Icon::PartlyCloudy) {
    if (!day.is<int>() || (day != 0 && day != 1)) condition.icon = Icon::Unavailable;
    else if (condition.icon == Icon::PartlyCloudy && day == 0) condition.icon = Icon::PartlyCloudyNight;
  }
  return condition;
}
}

Dashboard DashboardRefresh::projectWeather(std::time_t now) const {
  Dashboard dashboard;
  const auto today = daily.find(localDate(now));
  if (today != daily.end()) dashboard = today->second;
  const auto updatedAt = weatherAt <= now ? weatherAt : 0;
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
  if (!dashboard.timeAvailable) return {};
  projectComingHours(dashboard, hourly, now);
  const auto visible = [&](std::time_t report) {
    if (!report || report > now) return false;
    const auto age = now - report;
    if (age >= CurrentDelay && age < CurrentLifetime) dashboard.weatherDelayed = true;
    return age < CurrentLifetime;
  };
  dashboard.weatherAvailable = visible(temperature.reported);
  if (dashboard.weatherAvailable) dashboard.fahrenheit = temperature.value;
  if (visible(conditions.reported)) dashboard.condition = conditions.value;
  if (currentIcon.reported == conditions.reported && !dashboard.condition.empty()) dashboard.icon = currentIcon.value;
  if (visible(windSpeed.reported)) dashboard.windMph = windSpeed.value;
  if (visible(windDirection.reported)) dashboard.windFrom = windDirection.value;
  const auto newest = std::max({temperature.reported, conditions.reported, windSpeed.reported, windDirection.reported});
  dashboard.weatherExpired = newest && newest <= now && now - newest >= CurrentLifetime;
  return dashboard;
}
bool Dashboard::hasWeather() const {
  for (const auto& slot : comingHours) if (slot.temperatureAvailable || slot.icon != Icon::Unavailable) return true;
  return weatherAvailable || !condition.empty() || !windMph.empty() || !windFrom.empty() || !highF.empty() || !lowF.empty() ||
         !sunrise.empty() || !sunset.empty() || !uvPeak.empty() || moonPhase != MissingMoonPhase;
}

const char* Dashboard::weatherWarning() const {
  if (weatherExpired) return "Weather stale";
  if (weatherDelayed) return "Weather delayed";
  if (weatherPartial) return "Weather partial";
  return weatherAvailable ? "" : "No weather";
}

void DashboardRefresh::Retry::record(bool success, std::time_t now) {
  after = success ? 0 : now + delay;
  delay = success ? Initial : std::min(3600, delay * 2);
}

static bool complete(const Dashboard& data) {
  if (!data.weatherAvailable || data.condition.empty() || data.windMph.empty() || data.windFrom.empty() || data.highF.empty() ||
      data.lowF.empty() || data.sunrise.empty() || data.sunset.empty() || data.uvPeak.empty()) return false;
  for (const auto& slot : data.comingHours)
    if (!slot.temperatureAvailable || slot.icon == Icon::Unavailable) return false;
  return true;
}

void DashboardRefresh::updateWeather(WeatherTransport& transport, Clock& clock, std::time_t now) {
  if (weatherRetry.after ? now < weatherRetry.after : weatherAt && now - weatherAt < cadence) return;
  std::string body;
  const bool fetched = transport.fetch(body);
  std::time_t received;
  if (!clock.now(received) || received < now) return;
  JsonDocument document;
  if (!fetched || deserializeJson(document, body)) {
    weatherRetry.record(false, received);
    return;
  }
  const auto response = document.as<JsonVariantConst>();
  Dashboard candidate;
  const JsonVariantConst current = response["current"];
  const JsonVariantConst currentUnits = response["current_units"];
  const auto stamp = current["time"].as<std::time_t>();
  if (currentUnits["time"] == "unixtime" && current["time"].is<std::time_t>() && stamp > 0 && stamp <= received) {
    const JsonVariantConst degrees = current["temperature_2m"];
    if (currentUnits["temperature_2m"] == "°F" && inRange(degrees, -999, 999)) {
      candidate.weatherAvailable = true;
      temperature.accept(std::lround(degrees.as<double>()), stamp);
    }
    const auto condition = readCondition(current["weather_code"], current["is_day"]);
    if (condition.label) {
      candidate.condition = condition.label;
      conditions.accept(condition.label, stamp);
      if (condition.icon != Icon::Unavailable) currentIcon.accept(condition.icon, stamp);
    }
    readWind(candidate, current, currentUnits);
    if (!candidate.windMph.empty()) windSpeed.accept(candidate.windMph, stamp);
    if (!candidate.windFrom.empty()) windDirection.accept(candidate.windFrom, stamp);
  }

  const auto today = localDate(received);
  std::tm tomorrowLocal{};
  localtime_r(&received, &tomorrowLocal);
  ++tomorrowLocal.tm_mday;
  tomorrowLocal.tm_hour = 12;
  tomorrowLocal.tm_isdst = -1;
  const auto tomorrow = localDate(std::mktime(&tomorrowLocal));
  for (auto entry = daily.begin(); entry != daily.end();)
    if (entry->first != today && entry->first != tomorrow) entry = daily.erase(entry); else ++entry;
  const JsonVariantConst values = response["daily"];
  const JsonVariantConst units = response["daily_units"];
  const auto dates = values["time"].as<JsonArrayConst>();
  bool useful = candidate.hasWeather();
  constexpr int NoonOffset = 12 * 3600;
  if (units["time"] == "unixtime") for (size_t index = 0; index < dates.size(); ++index) {
    if (!dates[index].is<std::time_t>()) continue;
    const auto date = dates[index].as<std::time_t>();
    if (date < 0 || date > std::numeric_limits<std::time_t>::max() - NoonOffset) continue;
    const auto key = localDate(date + NoonOffset);
    if (key.empty() || (key != today && key != tomorrow)) continue;
    useful |= readDaily(daily[key], values, units, index, key.c_str());
    if (key == today) readDaily(candidate, values, units, index, key.c_str());
  }

  hourly.erase(hourly.begin(), hourly.upper_bound(received));
  const JsonVariantConst hours = response["hourly"];
  const JsonVariantConst hourUnits = response["hourly_units"];
  const auto times = hours["time"].as<JsonArrayConst>();
  std::map<std::time_t, ForecastSlot> incomingHours;
  const auto first = nextForecast(received);
  if (hourUnits["time"] == "unixtime") for (size_t index = 0; index < times.size(); ++index) {
    if (!times[index].is<std::time_t>()) continue;
    const auto instant = times[index].as<std::time_t>();
    if (instant < first || instant - received > 48 * 3600 || (instant - first) % ForecastInterval) continue;
    const JsonVariantConst degrees = hours["temperature_2m"][index];
    const auto icon = readCondition(hours["weather_code"][index], hours["is_day"][index]).icon;
    const bool hasTemperature = hourUnits["temperature_2m"] == "°F" && inRange(degrees, -999, 999);
    if (!hasTemperature && icon == Icon::Unavailable) continue;
    for (auto* slot : {&hourly[instant], &incomingHours[instant]}) {
      if (hasTemperature) { slot->temperatureAvailable = true; slot->fahrenheit = std::lround(degrees.as<double>()); }
      if (icon != Icon::Unavailable) slot->icon = icon;
    }
    useful = true;
  }
  projectComingHours(candidate, incomingHours, received);
  if (useful) weatherAt = received;
  const bool success = complete(candidate);
  if (success) weatherSuccessAt = received;
  weatherRetry.record(success, received);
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
  for (const auto report : {temperature.reported, conditions.reported, windSpeed.reported, windDirection.reported})
    if (report) for (const auto threshold : {CurrentDelay, CurrentLifetime})
      if (report + threshold > lastClock) seconds = std::min(seconds, unsigned(report + threshold - lastClock));
  return seconds;
}

Dashboard DashboardRefresh::update(WeatherTransport& transport, Clock& clock, TideTransport& tides, bool online) {
  std::time_t now;
  if (!clock.now(now)) return {};
  const auto handleCorrection = [&] {
    if (now >= lastClock) return;
    weatherRetry = {};
    tideRetry = {};
    if (weatherAt > now) weatherAt = 0;
    if (weatherSuccessAt > now) weatherSuccessAt = 0;
    if (tideAt > now) tideAt = 0;
    if (temperature.reported > now) temperature = {};
    if (conditions.reported > now) conditions = {};
    if (currentIcon.reported > now) currentIcon = {};
    if (windSpeed.reported > now) windSpeed = {};
    if (windDirection.reported > now) windDirection = {};
  };
  handleCorrection();
  if (!lastClock && storage) tideAt = window.restore(storage->load(), now);
  lastClock = now;
  if (online) {
    updateWeather(transport, clock, now);
    if (!clock.now(now)) return {};
    handleCorrection();
    lastClock = now;
    updateTides(tides, now);
  }
  if (!clock.now(now)) return {};
  handleCorrection();
  lastClock = now;
  auto result = projectWeather(now);
  result.weatherPartial = result.hasWeather() && !complete(result);
  result.tide = window.at(now);
  result.tideStale = result.tide.now && now - tideAt >= TideCadence;
  return result;
}
}
