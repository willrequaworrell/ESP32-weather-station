#include "tide.h"
#include <ArduinoJson.h>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <cstdint>

namespace coastal {
namespace {
constexpr int Hour = 3600;
constexpr int WindowHours = 48;
constexpr int MaxTurnGap = 9 * Hour;
constexpr int MaxTurns = 16;
constexpr uint32_t StationVersion = 8450768 * 100 + 1;
std::time_t windowStart(std::time_t now) {
  return now - now % (24 * Hour) - 6 * Hour;
}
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

TideWindow readTidePredictions(TideTransport& source, std::time_t now) {
  const auto start = windowStart(now);
  const auto url = "https://api.tidesandcurrents.noaa.gov/api/prod/datagetter?product=predictions"
                   "&application=FoglandDashboard&begin_date=" + utc(start, "%Y%m%d%%20%H:%M") +
                   "&range=" + std::to_string(WindowHours) +
                   "&datum=MLLW&station=8450768&time_zone=gmt&units=english&format=json&interval=";
  std::string body;
  JsonDocument response;
  TideWindow tide;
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
      tide.turns.push_back({instant, high});
      break;
    }
    if (!matched) return {};
  }
  if (start + WindowHours * Hour - previous > MaxTurnGap) return {};
  return tide;
}

namespace {
struct SavedWindow {
  uint32_t stationVersion = StationVersion;
  uint32_t fetched = 0;
  float samples[WindowHours * Hour / TidePredictions::SampleSeconds + 1]{};
  int32_t turns[MaxTurns]{};
};
uint32_t checksum(const std::string& bytes) {
  uint32_t hash = 2166136261u;
  for (unsigned char byte : bytes) hash = (hash ^ byte) * 16777619u;
  return hash;
}
}

std::string TideWindow::encode(std::time_t fetched) const {
  SavedWindow data;
  if (turns.size() > MaxTurns || feet.size() != sizeof data.samples / sizeof(float)) return {};
  data.fetched = fetched;
  std::copy(feet.begin(), feet.end(), data.samples);
  for (size_t index = 0; index < turns.size(); ++index) {
    const auto& turn = turns[index];
    data.turns[index] = (turn.instant - start + 1) * (turn.high ? 1 : -1);
  }
  std::string bytes(reinterpret_cast<const char*>(&data), sizeof data);
  const auto hash = checksum(bytes);
  return bytes.append(reinterpret_cast<const char*>(&hash), sizeof hash);
}

std::time_t TideWindow::restore(const std::string& bytes, std::time_t now) {
  SavedWindow data;
  uint32_t hash;
  if (bytes.size() != sizeof data + sizeof hash) return 0;
  std::memcpy(&hash, bytes.data() + sizeof data, sizeof hash);
  if (hash != checksum(bytes.substr(0, sizeof data))) return 0;
  std::memcpy(&data, bytes.data(), sizeof data);
  if (data.stationVersion != StationVersion || data.fetched > now) return 0;
  TideWindow candidate;
  candidate.start = windowStart(data.fetched);
  candidate.feet.assign(std::begin(data.samples), std::end(data.samples));
  for (auto offset : data.turns) {
    if (!offset) break;
    if (offset < -WindowHours * Hour - 1 || offset > WindowHours * Hour + 1) return 0;
    candidate.turns.push_back({candidate.start + std::abs(offset) - 1, offset > 0});
  }
  if (!candidate.at(now).now) return 0;
  *this = std::move(candidate);
  return data.fetched;
}

TidePredictions TideWindow::at(std::time_t now) const {
  if (feet.empty() || now < start + 4 * Hour || (now - start) / Hour + 14 > WindowHours) return {};
  TidePredictions tide;
  for (const auto& turn : turns) {
    if (now >= turn.instant && now < turn.instant + 60) tide.status = turn.high ? TideStatus::High : TideStatus::Low;
    if (turn.instant <= now) continue;
    auto& label = turn.high ? tide.nextHigh : tide.nextLow;
    if (label.empty()) label = eventTime(turn.instant, now);
    if (tide.status == TideStatus::Unavailable) tide.status = turn.high ? TideStatus::Rising : TideStatus::Falling;
  }
  if (tide.nextHigh.empty() || tide.nextLow.empty()) return {};
  tide.start = start;
  tide.now = now;
  tide.feet = feet;
  return tide;
}
}
