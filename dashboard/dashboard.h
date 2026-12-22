#pragma once
#include "tide.h"
#include <array>
#include <string>
#include <ctime>
#include <map>

namespace coastal {
enum class Icon { Unavailable, Sun, Moon, PartlyCloudy, Cloud, Fog, Rain, Snow, Thunder, PartlyCloudyNight };
struct WeatherTransport {
  virtual ~WeatherTransport() = default;
  virtual bool fetch(std::string& body) = 0;
};
struct Clock {
  virtual ~Clock() = default;
  virtual bool now(std::time_t& time) = 0;
};
struct ForecastSlot {
  std::string localTime;
  bool temperatureAvailable = false;
  int fahrenheit = 0;
  Icon icon = Icon::Unavailable;
};
struct Dashboard {
  TidePredictions tide;
  bool weatherAvailable = false;
  bool weatherDelayed = false;
  bool weatherExpired = false;
  bool tideStale = false;
  bool weatherPartial = false;
  int fahrenheit = 0;
  std::string condition;
  Icon icon = Icon::Unavailable;
  std::string windMph, windFrom;
  std::string highF, lowF;
  std::string uvPeak;
  std::string sunrise, sunset;
  static constexpr double MissingMoonPhase = -1;
  double moonPhase = MissingMoonPhase;
  bool sunriseTomorrow = false;
  bool timeAvailable = false;
  std::string localDateTime = "Time unavailable";
  std::array<ForecastSlot, 4> comingHours;
  bool hasWeather() const;
  const char* weatherWarning() const;
};
struct TideStorage {
  virtual ~TideStorage() = default;
  virtual std::string load() = 0;
  virtual void save(const std::string& bytes) = 0;
};
class DashboardRefresh {
public:
  explicit DashboardRefresh(unsigned seconds, TideStorage* store = nullptr) : cadence(seconds), storage(store) {}
  Dashboard update(WeatherTransport&, Clock&, TideTransport&, bool online);
  unsigned nextDisplaySeconds() const;
  std::time_t weatherLastUpdate() const { return weatherSuccessAt; }
  unsigned weatherRetrySeconds() const { return weatherRetry.remaining(lastClock); }
  unsigned tideRetrySeconds() const { return tideRetry.remaining(lastClock); }
  std::time_t tideLastUpdate() const { return tideAt; }
private:
  void updateWeather(WeatherTransport&, Clock&, std::time_t now);
  Dashboard projectWeather(std::time_t now) const;
  void updateTides(TideTransport&, std::time_t now);
  struct Retry {
    static constexpr int Initial = 300;
    std::time_t after = 0;
    int delay = Initial;
    unsigned remaining(std::time_t now) const { return after > now ? after - now : 0; }
    void record(bool success, std::time_t now);
  } weatherRetry, tideRetry;
  std::time_t lastClock = 0;
  unsigned cadence;
  TideStorage* storage;
  template<class Value> struct ReportField {
    Value value{};
    std::time_t reported = 0;
    void accept(Value next, std::time_t stamp) {
      if (stamp >= reported) { value = std::move(next); reported = stamp; }
    }
  };
  ReportField<int> temperature;
  ReportField<std::string> conditions, windSpeed, windDirection;
  ReportField<Icon> currentIcon;
  std::map<std::time_t, ForecastSlot> hourly;
  std::map<std::string, Dashboard> daily;
  std::time_t weatherAt = 0;
  std::time_t weatherSuccessAt = 0;
  TideWindow window;
  std::time_t tideAt = 0;
};
}
