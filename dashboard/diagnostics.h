#pragma once
#include <array>
#include <cstdint>
#include <ctime>
#include <string>

namespace coastal {
class DiagnosticsButton {
public:
  bool sample(bool pressed, uint32_t now);
private:
  bool raw = false, stable = false;
  uint32_t changedAt = 0, pressedAt = 0;
};

struct RequestStats {
  unsigned count = 0, lastMs = 0, maxMs = 0;
  void record(unsigned elapsedMs);
};

enum class WeatherProblem { None, Unavailable, Stale, Partial };
enum class TideProblem { None, Unavailable, Stale };

using DiagnosticsRows = std::array<std::string, 9>;
struct Diagnostics {
  uint64_t uptimeSeconds = 0;
  bool online = false, updateFailed = false;
  bool weatherRetrying = false, tideRetrying = false;
  int rssi = 0;
  std::time_t weatherAt = 0, tideAt = 0, syncedAt = 0;
  WeatherProblem weatherProblem = WeatherProblem::Unavailable;
  TideProblem tideProblem = TideProblem::Unavailable;
  unsigned freeHeap = 0, minHeap = 0, largestBlock = 0;
  unsigned dashboardRefreshes = 0, diagnosticsRefreshes = 0;
  RequestStats weatherRequests, tideRequests;
  DiagnosticsRows rows() const;
};
}
