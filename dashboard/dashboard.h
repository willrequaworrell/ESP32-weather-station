#pragma once
#include <string>
#include <ctime>

namespace coastal {
enum class Icon { Unavailable, Sun, Moon, PartlyCloudy, Cloud, Fog, Rain, Snow, Thunder };
struct WeatherTransport {
  virtual ~WeatherTransport() = default;
  virtual bool fetch(std::string& body) = 0;
};
struct Clock {
  virtual ~Clock() = default;
  virtual bool now(std::time_t& time) = 0;
};
struct Dashboard {
  bool weatherAvailable = false;
  int fahrenheit = 0;
  std::string condition;
  Icon icon = Icon::Unavailable;
  std::string windMph, windFrom;
  std::string highF, lowF;
  std::string uvPeak;
  std::string sunrise, sunset;
  bool sunriseTomorrow = false;
  bool timeAvailable = false;
  std::string localDateTime = "Time unavailable";
};
Dashboard refresh(WeatherTransport& transport, Clock& clock);
}
