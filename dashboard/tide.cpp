#include "tide.h"
#include <ArduinoJson.h>
#include <cstdio>
#include <cstdlib>
#include <cmath>

namespace coastal {
namespace {
constexpr int Hour = 3600;
constexpr int WindowHours = 48;
constexpr int MaxTurnGap = 9 * Hour;
bool readFeet(JsonObjectConst row, float& feet) {
  const char* text = row["v"];
  if (!text || !*text) return false;
  char* end;
  feet = std::strtof(text, &end);
  return !*end && std::isfinite(feet) && std::abs(feet) < 20;
}
std::string utc(std::time_t instant, const char* format) {
  std::tm time{};
  char buffer[32];
  if (!gmtime_r(&instant, &time) || !std::strftime(buffer, sizeof buffer, format, &time)) return {};
  return buffer;
}

std::string eventTime(std::time_t instant, std::time_t now) {
  std::tm local{}, today{};
  localtime_r(&now, &today);
  localtime_r(&instant, &local);
  char day[8]{};
  if (today.tm_yday != local.tm_yday) std::strftime(day, sizeof day, "%a ", &local);
  char label[24];
  std::snprintf(label, sizeof label, "%d:%02d %s", (local.tm_hour + 11) % 12 + 1,
                local.tm_min, local.tm_hour < 12 ? "AM" : "PM");
  const auto display = std::string(day) + label;
  for (auto adjacent : {instant - Hour, instant + Hour}) {
    std::tm other{};
    localtime_r(&adjacent, &other);
    if (other.tm_hour == local.tm_hour) return display + (local.tm_isdst ? " EDT" : " EST");
  }
  return display;
}
}

TidePredictions readTidePredictions(TideTransport& source, std::time_t now) {
  const auto start = now - now % (24 * Hour) - 6 * Hour;
  const auto url = "https://api.tidesandcurrents.noaa.gov/api/prod/datagetter?product=predictions"
                   "&application=FoglandDashboard&begin_date=" + utc(start, "%Y%m%d%%20%H:%M") +
                   "&range=" + std::to_string(WindowHours) +
                   "&datum=MLLW&station=8450768&time_zone=gmt&units=english&format=json&interval=";
  std::string body;
  JsonDocument response;
  TidePredictions tide;
  tide.now = now;
  tide.start = start;
  if (!source.fetch(url + "15", body) || deserializeJson(response, body)) return {};
  const auto samples = response["predictions"].as<JsonArrayConst>();
  if (samples.size() != WindowHours * Hour / TidePredictions::SampleSeconds + 1) return {};
  tide.feet.reserve(samples.size());
  float feet;
  for (JsonObjectConst sample : samples) {
    const auto instant = start + tide.feet.size() * TidePredictions::SampleSeconds;
    if (sample["t"] != utc(instant, "%Y-%m-%d %H:%M") || !readFeet(sample, feet)) return {};
    tide.feet.push_back(feet);
  }
  response.clear();
  body.clear();
  if (!source.fetch(url + "hilo", body) || deserializeJson(response, body)) return {};
  auto previous = start - 1;
  bool previousHigh = false;
  for (JsonObjectConst event : response["predictions"].as<JsonArrayConst>()) {
    const std::string stamp = event["t"] | "";
    const bool high = event["type"] == "H";
    if ((!high && event["type"] != "L") || !readFeet(event, feet) || stamp.size() != 16 ||
        stamp[14] < '0' || stamp[14] > '5' || stamp[15] < '0' || stamp[15] > '9') return {};
    bool matched = false;
    for (int offset = 0; offset <= WindowHours; ++offset) {
      const auto hour = start + offset * Hour;
      if (stamp.compare(0, 14, utc(hour, "%Y-%m-%d %H:"))) continue;
      const auto instant = hour + std::atoi(stamp.c_str() + 14) * 60;
      if (instant <= previous || instant > start + WindowHours * Hour ||
          (previous >= start && previousHigh == high) || instant - previous > MaxTurnGap) return {};
      const auto nearest = (instant - start + TidePredictions::SampleSeconds / 2) / TidePredictions::SampleSeconds;
      if (std::abs(tide.feet[nearest] - feet) > 0.1f) return {};
      matched = true;
      previous = instant;
      previousHigh = high;
      if (now >= instant && now < instant + 60) tide.status = high ? TideStatus::High : TideStatus::Low;
      if (instant <= now) break;
      auto& label = high ? tide.nextHigh : tide.nextLow;
      if (label.empty()) label = eventTime(instant, now);
      if (tide.status == TideStatus::Unavailable) tide.status = high ? TideStatus::Rising : TideStatus::Falling;
      break;
    }
    if (!matched) return {};
  }
  if (tide.nextHigh.empty() || tide.nextLow.empty() || start + WindowHours * Hour - previous > MaxTurnGap) return {};
  return tide;
}
}
