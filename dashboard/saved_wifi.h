#pragma once
#include <cstddef>

namespace coastal {
struct WifiNetwork {
  const char *ssid;
  const char *password;
};

template<class Radio, std::size_t Count>
void joinSavedWifi(Radio &radio, const WifiNetwork (&networks)[Count]) {
  constexpr unsigned WifiTimeoutMs = 15000;
  for (const auto &network : networks) {
    if (radio.connected()) return;
    radio.begin(network);
    const auto start = radio.now();
    while (!radio.connected() && radio.now() - start < WifiTimeoutMs) radio.wait(100);
    if (!radio.connected()) radio.cancel();
  }
}

class WifiRetry {
public:
  template<class Radio, std::size_t Count>
  void connect(Radio &radio, const WifiNetwork (&networks)[Count]) {
    constexpr unsigned RetryMs = 30000;
    if (backingOff && !radio.connected() && radio.now() - failedAt < RetryMs) return;
    joinSavedWifi(radio, networks);
    backingOff = !radio.connected();
    if (backingOff) failedAt = radio.now();
  }

private:
  bool backingOff = false;
  unsigned failedAt = 0;
};
}
