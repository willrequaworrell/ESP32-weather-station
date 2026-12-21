#include "diagnostics.h"
#include <algorithm>
#include <cstdio>

#if defined(ARDUINO)
#include "firmware_version.h"
#else
#define FIRMWARE_VERSION "host-test"
#endif

namespace coastal {
bool DiagnosticsButton::sample(bool pressed, uint32_t now) {
  constexpr uint32_t DebounceMs = 30, SetupHoldMs = 3000;
  if (pressed != raw) {
    raw = pressed;
    changedAt = now;
  }
  if (stable == raw || now - changedAt < DebounceMs) return false;
  stable = raw;
  if (stable) {
    pressedAt = changedAt;
    return false;
  }
  return changedAt - pressedAt < SetupHoldMs;
}

void RequestStats::record(unsigned elapsedMs) {
  ++count;
  lastMs = elapsedMs;
  maxMs = std::max(maxMs, elapsedMs);
}

namespace {
std::string timestamp(std::time_t epoch) {
  if (!epoch) return "Never";
  std::tm utc{};
  char text[32];
  if (!gmtime_r(&epoch, &utc) || !std::strftime(text, sizeof text, "%Y-%m-%d %H:%M UTC", &utc))
    return "Unavailable";
  return text;
}

std::string requests(const RequestStats& stats) {
  if (!stats.count) return "No requests";
  return std::to_string(stats.count) + " / " + std::to_string(stats.lastMs) + " / " +
         std::to_string(stats.maxMs) + " ms";
}
}

DiagnosticsRows Diagnostics::rows() const {
  const char* weather = weatherProblem == WeatherProblem::Stale ? " | Weather is out of date" :
                        weatherProblem == WeatherProblem::Partial ? " | Some weather readings are missing" :
                        weatherProblem == WeatherProblem::Unavailable ? " | Weather unavailable" : "";
  const char* tide = tideProblem == TideProblem::Stale ? " | Tide predictions are out of date" :
                     tideProblem == TideProblem::Unavailable ? " | Tides unavailable" : "";
  char uptime[48];
  std::snprintf(uptime, sizeof uptime, "%llud %02uh %02um %02us", (unsigned long long)(uptimeSeconds / 86400),
                unsigned(uptimeSeconds / 3600 % 24), unsigned(uptimeSeconds / 60 % 60), unsigned(uptimeSeconds % 60));
  return {{
    "Firmware " FIRMWARE_VERSION "  |  Uptime " + std::string(uptime),
    online ? "Wi-Fi signal: " + std::to_string(rssi) + " dBm" : "Wi-Fi: Offline",
    "Weather Last Update: " + timestamp(weatherAt) + weather + (weatherRetrying ? " | Will retry" : ""),
    "Tide Last Update: " + timestamp(tideAt) + tide + (tideRetrying ? " | Will retry" : ""),
    "Last time sync: " + timestamp(syncedAt) + (syncedAt ? "" : " | Waiting for time sync"),
    updateFailed ? "Firmware update failed" : "No firmware update failure reported",
    "Heap bytes (free / minimum / largest): " + std::to_string(freeHeap) + " / " +
      std::to_string(minHeap) + " / " + std::to_string(largestBlock),
    "HTTP (count / last / max): Weather " + requests(weatherRequests) + "  |  NOAA " + requests(tideRequests),
    "Panel refreshes: Dashboard " + std::to_string(dashboardRefreshes) + "  |  Diagnostics " +
      std::to_string(diagnosticsRefreshes)
  }};
}
}
