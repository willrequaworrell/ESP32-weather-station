#include "diagnostics.h"
#include <cassert>

using namespace coastal;

int main() {
  DiagnosticsButton button;
  assert(!button.sample(false, 0));
  assert(!button.sample(true, 100));
  assert(!button.sample(true, 130));
  assert(!button.sample(false, 200));
  assert(button.sample(false, 230));
  assert(!button.sample(false, 260));
  assert(!button.sample(true, 300));
  assert(!button.sample(true, 330));
  assert(!button.sample(false, 3300));
  assert(!button.sample(false, 3330));
  assert(!button.sample(true, 3400));
  assert(!button.sample(false, 3410));
  assert(!button.sample(false, 3450));
  assert(!button.sample(true, UINT32_MAX - 50));
  assert(!button.sample(true, UINT32_MAX - 20));
  assert(!button.sample(false, 25));
  assert(button.sample(false, 55));

  Diagnostics diagnostics;
  auto rows = diagnostics.rows();
  assert(rows[1].find("Offline") != std::string::npos);
  assert(rows[2].find("Never") != std::string::npos);
  assert(rows[4].find("Never") != std::string::npos);
  assert(rows[7].find("No requests") != std::string::npos);
  diagnostics.online = true;
  diagnostics.rssi = -68;
  diagnostics.weatherProblem = WeatherProblem::Partial;
  diagnostics.weatherRetrying = true;
  diagnostics.updateFailed = true;
  diagnostics.weatherAt = 1767225600;
  diagnostics.tideProblem = TideProblem::Stale;
  diagnostics.syncedAt = 1767225660;
  diagnostics.weatherRequests.record(155);
  diagnostics.weatherRequests.record(52);
  rows = diagnostics.rows();
  assert(rows[1].find("-68 dBm") != std::string::npos);
  const DiagnosticsRows expected{{
    "Firmware host-test  |  Uptime 0d 00h 00m 00s",
    "Wi-Fi signal: -68 dBm",
    "Weather Last Update: 2026-01-01 00:00 UTC | Some weather readings are missing | Will retry",
    "Tide Last Update: Never | Tide predictions are out of date",
    "Last time sync: 2026-01-01 00:01 UTC",
    "Firmware update failed",
    "Heap bytes (free / minimum / largest): 0 / 0 / 0",
    "HTTP (count / last / max): Weather 2 / 52 / 155 ms  |  NOAA No requests",
    "Panel refreshes: Dashboard 0  |  Diagnostics 0"
  }};
  assert(rows == expected);
}
