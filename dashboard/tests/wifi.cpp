#include <cassert>
#include <string>
#include <vector>
#include "saved_wifi.h"

namespace config {
constexpr char WifiSsid[] = "house";
constexpr char WifiPassword[] = "test-house";
}
#include "legacy_wifi_config.h"

using namespace coastal;
constexpr WifiNetwork networks[] = {{"phone", "test-phone"}, {"house", "test-house"}};

struct Radio {
  std::vector<std::string> attempts;
  bool online = false;
  bool connected() const { return online; }
  std::string available = "phone";
  unsigned elapsed = 0;
  unsigned cancellations = 0;
  bool pending = false;
  unsigned now() const { return elapsed; }
  void wait(unsigned ms) {
    elapsed += ms;
    online = pending;
  }
  void cancel() { ++cancellations; pending = false; }
  void begin(const WifiNetwork &network) {
    attempts.push_back(network.ssid);
    pending = available == network.ssid && std::string(network.password) == "test-" + available;
  }
};

int main() {
  Radio radio;
  joinSavedWifi(radio, networks);
  assert(radio.attempts == std::vector<std::string>{"phone"});

  Radio fallback;
  fallback.available = "house";
  joinSavedWifi(fallback, networks);
  assert((fallback.attempts == std::vector<std::string>{"phone", "house"}));
  assert(fallback.connected());
  fallback.available = "phone";
  joinSavedWifi(fallback, networks);
  assert(fallback.attempts.size() == 2);
  fallback.online = false;
  joinSavedWifi(fallback, networks);
  assert(fallback.attempts.size() == 3 && fallback.attempts.back() == "phone");

  Radio rejected;
  constexpr WifiNetwork changed[] = {{"phone", "outdated"}, {"phone", "test-phone"}};
  joinSavedWifi(rejected, changed);
  assert(rejected.connected() && rejected.cancellations == 1);
  assert(rejected.elapsed == 15100);

  Radio offline;
  offline.available = "none";
  WifiRetry wifi;
  wifi.connect(offline, networks);
  assert(!offline.connected() && offline.cancellations == 2);
  offline.available = "phone";
  wifi.connect(offline, networks);
  assert(offline.attempts.size() == 2);
  offline.elapsed += 30000;
  wifi.connect(offline, networks);
  assert(offline.connected() && offline.attempts.size() == 3);

  Radio legacy;
  legacy.available = "house";
  joinSavedWifi(legacy, config::WifiNetworks);
  assert(legacy.connected() && legacy.attempts.size() == 1);
}
