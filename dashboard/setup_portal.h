#pragma once
#include <DNSServer.h>
#include <WebServer.h>
#include "wifi_store.h"

namespace coastal {
class SetupPortal {
public:
  SetupPortal();
  bool start();
  SetupState poll(const WifiStore& store, bool cancel);
  const String& networkName() const { return ssid; }
  const String& setupSecret() const { return secret; }
  static constexpr const char* Address = "192.168.4.1";

private:
  void page();
  void join();
  void scan();
  void sendPage(int status, const String& body, bool refresh = false);
  bool isSetupClient();
  void stop();

  WebServer server{80};
  DNSServer dns;
  WifiSetup setup;
  String ssid;
  String secret;
  String token;
};
}
