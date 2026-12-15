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
struct TideWindow {
  std::time_t start = 0;
  std::vector<float> feet;
  struct Turn { std::time_t instant; bool high; };
  std::vector<Turn> turns;
  TidePredictions at(std::time_t now) const;
  std::string encode(std::time_t fetched) const;
  std::time_t restore(const std::string& bytes, std::time_t now);
};
TideWindow readTidePredictions(TideTransport& source, std::time_t now);
}
