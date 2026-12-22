#include "wifi_setup.h"
#include "home_button.h"
#include <cassert>

using namespace coastal;

struct Store {
  Credentials saved;
  bool writable = true;
  Credentials load() const { return saved; }
  bool save(const Credentials& value) {
    if (!writable) return false;
    saved = value;
    return true;
  }
};

struct Radio {
  unsigned time = 0;
  bool linked = false;
  bool addressed = true;
  std::string network;
  Credentials attempted;
  unsigned now() const { return time; }
  void begin(const Credentials& value) { attempted = value; network = value.ssid; }
  std::string connectedNetwork() const { return linked && addressed ? network : ""; }
  void cancel() { linked = false; }
};

int main() {
  HomeButton button;
  assert(button.sample(true, 0) == HomePress::None);
  assert(button.sample(true, 30) == HomePress::None);
  assert(button.sample(false, 100) == HomePress::None);
  assert(button.sample(false, 130) == HomePress::Short);
  assert(button.sample(true, 200) == HomePress::None);
  assert(button.sample(true, 230) == HomePress::None);
  assert(button.sample(true, 3229) == HomePress::None);
  assert(button.sample(true, 3230) == HomePress::Hold);
  assert(button.sample(true, 4000) == HomePress::None);
  assert(button.sample(false, 4100) == HomePress::None);
  assert(button.sample(false, 4130) == HomePress::None);
  Radio radio;
  Store store;
  WifiSetup setup;
  assert(setup.startOnBoot(store.load()));
  setup.open(radio.now());
  assert(setup.submit(radio, {"Home", "test-password"}));
  assert(store.load().ssid.empty());
  radio.linked = true;
  setup.tick(radio, store);
  assert(setup.state() == SetupState::Confirming);
  assert(store.load().ssid == "Home");
  setup.cancel(radio);
  assert(radio.linked && !setup.submit(radio, {"Other", "test-password"}));
  radio.time += 4999;
  setup.tick(radio, store);
  assert(setup.state() == SetupState::Confirming);
  ++radio.time;
  setup.tick(radio, store);
  assert(setup.state() == SetupState::Success);
  WifiSetup reboot;
  assert(!reboot.startOnBoot(store.load()));
  assert(store.load().ssid == "Home");

  reboot.open(radio.now());
  assert(reboot.submit(radio, {"Other", "wrong-password"}));
  assert(!radio.linked && radio.attempted.ssid == "Other");
  radio.linked = true;
  radio.addressed = false;
  reboot.tick(radio, store);
  assert(store.load().ssid == "Home");
  radio.addressed = true;
  radio.network = "Home";
  radio.time += 14999;
  reboot.tick(radio, store);
  assert(reboot.state() == SetupState::Joining);
  ++radio.time;
  reboot.tick(radio, store);
  assert(reboot.state() == SetupState::JoinFailed);
  assert(store.load().ssid == "Home");

  assert(reboot.submit(radio, {"Other", "correct-password"}));
  radio.linked = true;
  store.writable = false;
  reboot.tick(radio, store);
  assert(reboot.state() == SetupState::SaveFailed);
  assert(store.load().password == "test-password");
  assert(!WifiSetup{}.startOnBoot(store.load()));

  radio.time += 599999;
  reboot.tick(radio, store);
  assert(reboot.state() == SetupState::SaveFailed);
  ++radio.time;
  reboot.tick(radio, store);
  assert(reboot.state() == SetupState::Expired);
  assert(!reboot.submit(radio, {"Other", "correct-password"}));
  assert(store.load().ssid == "Home");
  assert(WifiSetup{}.startOnBoot(Store{}.load()));
  reboot.open(radio.now());
  assert(reboot.submit(radio, {"Home", "incorrect"}));
  radio.linked = true;
  reboot.cancel(radio);
  reboot.tick(radio, store);
  assert(!radio.linked && reboot.state() == SetupState::Closed);
  assert(store.load().password == "test-password");
  reboot.open(radio.now());
  assert(reboot.submit(radio, {"Other", "correct-password"}));
  reboot.cancelFromPhone(radio);
  radio.time += 4999;
  reboot.tick(radio, store);
  assert(reboot.state() == SetupState::Canceled);
  assert(!reboot.submit(radio, {"Other", "correct-password"}));
  reboot.cancelFromPhone(radio);
  radio.time++;
  reboot.tick(radio, store);
  assert(reboot.state() == SetupState::Closed);
  assert(store.load().ssid == "Home");
}
