#pragma once
#include <ctime>
#include <string>
#include <vector>

namespace coastal {
struct TideTransport {
  virtual ~TideTransport() = default;
  virtual bool fetch(const std::string& url, std::string& body) = 0;
};
enum class TideStatus { Unavailable, Rising, Falling, High, Low };
struct TidePredictions {
  static constexpr int SampleSeconds = 900;
  std::time_t start = 0, now = 0;
  std::vector<float> feet;
  TideStatus status = TideStatus::Unavailable;
  std::string nextHigh, nextLow;
};
TidePredictions readTidePredictions(TideTransport& source, std::time_t now);
}
