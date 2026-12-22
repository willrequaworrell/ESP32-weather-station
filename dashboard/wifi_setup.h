#pragma once
#include <string>

namespace coastal {
struct Credentials {
  std::string ssid;
  std::string password;
  bool valid() const {
    return !ssid.empty() && ssid.size() <= 32 && password.size() <= 64 &&
           ssid.find('\0') == std::string::npos && password.find('\0') == std::string::npos;
  }
};

enum class SetupState { Closed, Ready, Joining, JoinFailed, SaveFailed, Success, Expired, Confirming, Canceled };

class WifiSetup {
public:
  bool startOnBoot(const Credentials& saved) const { return !saved.valid(); }
  SetupState state() const { return current; }
  bool showingConfirmation() const {
    return current == SetupState::Confirming || current == SetupState::Canceled;
  }
  void open(unsigned now) { current = SetupState::Ready; activityAt = now; }
  void activity(unsigned now) { activityAt = now; }

  template<class Radio>
  void cancel(Radio& radio) {
    if (current == SetupState::Confirming) return;
    radio.cancel();
    candidate = {};
    current = SetupState::Closed;
  }

  template<class Radio>
  void cancelFromPhone(Radio& radio) {
    if (showingConfirmation()) return;
    cancel(radio);
    current = SetupState::Canceled;
    confirmedAt = radio.now();
  }

  template<class Radio>
  bool submit(Radio& radio, const Credentials& credentials) {
    if ((current != SetupState::Ready && current != SetupState::JoinFailed &&
         current != SetupState::SaveFailed) || !credentials.valid()) return false;
    candidate = credentials;
    radio.cancel();
    radio.begin(candidate);
    activityAt = attemptAt = radio.now();
    current = SetupState::Joining;
    return true;
  }

  template<class Radio, class Store>
  void tick(Radio& radio, Store& store) {
    if (showingConfirmation() && radio.now() - confirmedAt >= 5000U)
      current = current == SetupState::Canceled ? SetupState::Closed : SetupState::Success;
    if (current == SetupState::Joining) {
      if (radio.connectedNetwork() == candidate.ssid) {
        current = store.save(candidate) ? SetupState::Confirming : SetupState::SaveFailed;
        if (current == SetupState::Confirming) confirmedAt = radio.now();
        else radio.cancel();
      } else if (radio.now() - attemptAt >= 15000U) {
        radio.cancel();
        current = SetupState::JoinFailed;
      }
      if (current != SetupState::Joining) candidate = {};
    }
    if ((current == SetupState::Ready || current == SetupState::JoinFailed ||
         current == SetupState::SaveFailed) && radio.now() - activityAt >= 600000U)
      current = SetupState::Expired;
  }

private:
  Credentials candidate;
  SetupState current = SetupState::Closed;
  unsigned activityAt = 0;
  unsigned attemptAt = 0;
  unsigned confirmedAt = 0;
};
}
