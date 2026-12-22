#include "setup_portal.h"
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_system.h>

namespace coastal {
constexpr const char* SetupPortal::Address;
namespace {
const IPAddress SetupIp(192, 168, 4, 1);
constexpr char PortalUrl[] = "http://192.168.4.1/";

String randomHex() {
  char text[17];
  const auto first = esp_random();
  const auto second = esp_random();
  snprintf(text, sizeof text, "%08lx%08lx", static_cast<unsigned long>(first), static_cast<unsigned long>(second));
  return text;
}

String escapeHtml(const String& value) {
  String escaped = value;
  escaped.replace("&", "&amp;");
  escaped.replace("<", "&lt;");
  escaped.replace(">", "&gt;");
  escaped.replace("\"", "&quot;");
  escaped.replace("'", "&#39;");
  return escaped;
}

struct SetupRadio {
  unsigned now() const { return millis(); }
  void begin(const Credentials& value) { WiFi.begin(value.ssid.c_str(), value.password.c_str()); }
  std::string connectedNetwork() const {
    if (WiFi.status() != WL_CONNECTED || !uint32_t(WiFi.localIP())) return {};
    return WiFi.SSID().c_str();
  }
  void cancel() { WiFi.disconnect(); }
};
}

SetupPortal::SetupPortal() {
  server.onNotFound([this] {
    if (!isSetupClient()) return;
    if (server.method() == HTTP_GET) {
      if (server.hostHeader() == Address) {
        if (!server.hasArg("poll") && server.uri() == "/") setup.activity(millis());
        page();
      }
      else {
        server.sendHeader("Location", PortalUrl);
        server.send(302);
      }
      return;
    }
    if (server.method() != HTTP_POST || server.hostHeader() != Address || server.arg("token") != token) {
      server.send(403);
      return;
    }
    if (setup.showingConfirmation()) page();
    else if (server.uri() == "/join") join();
    else if (server.uri() == "/cancel") {
      SetupRadio radio;
      setup.cancelFromPhone(radio);
      page();
    } else if (server.uri() == "/scan" && setup.state() != SetupState::Joining) {
      setup.activity(millis());
      scan();
      server.sendHeader("Location", PortalUrl);
      server.send(303);
    } else server.send(404);
  });
}

bool SetupPortal::start() {
  if (!WiFi.mode(WIFI_AP_STA)) return false;
  WiFi.disconnect();
  ssid = "Worrell Weather-" + randomHex().substring(0, 8);
  secret = randomHex();
  token = randomHex() + randomHex();
  if (!WiFi.softAPConfig(SetupIp, SetupIp, IPAddress(255, 255, 255, 0)) ||
      !WiFi.softAP(ssid.c_str(), secret.c_str()) || !dns.start(53, "*", SetupIp)) {
    stop();
    return false;
  }
  server.begin();
  scan();
  setup.open(millis());
  return true;
}

void SetupPortal::scan() {
  if (WiFi.scanComplete() == WIFI_SCAN_RUNNING) return;
  WiFi.scanDelete();
  WiFi.scanNetworks(true);
}

bool SetupPortal::isSetupClient() {
  if (server.client().localIP() == SetupIp) return true;
  server.send(404);
  return false;
}

void SetupPortal::sendPage(int status, const String& body, bool refresh) {
  String html = F("<!doctype html><html lang=en><meta charset=utf-8>"
                  "<meta name=viewport content='width=device-width, initial-scale=1'>"
                  "<title>Worrell Weather Station Wi-Fi Setup</title><style>h1{font-size:1.5rem}body{font:1.1rem system-ui;max-width:30rem;"
                  "margin:2rem auto;padding:0 1rem}select,input,button{box-sizing:border-box;"
                  "display:block;width:100%;font:inherit;padding:.6rem;margin:.4rem 0 1rem}"
                  "button.primary{-webkit-appearance:none;appearance:none;border:0;border-radius:.5rem;"
                  "background:#125577;color:white;font-weight:700;min-height:48px}"
                  "button.primary:active{background:#0b3952}"
                  "[role=status]{display:flex;align-items:center;gap:.7rem;font-weight:600}"
                  "[role=status]::before{content:'';flex:none;width:1em;height:1em;border-radius:50%;"
                  "border:3px solid #ccd7de;border-top-color:#125577;animation:spin 1s linear infinite}"
                  "@keyframes spin{to{transform:rotate(1turn)}}"
                  "@media(prefers-reduced-motion:reduce){[role=status]::before{animation:none}}"
                  "[role=alert]{background:#ffebeb;color:#831b21;border-left:4px solid #bc2531;"
                  "padding:.85rem 1rem;border-radius:.5rem;line-height:1.4}"
                  "[role=alert] strong{display:block;margin-bottom:.25rem}</style>");
  if (refresh) html += F("<meta http-equiv=refresh content='2;url=/?poll=1'>");
  html += F("<h1>Worrell Weather Station</h1>");
  html += body;
  if (setup.state() != SetupState::Closed && !setup.showingConfirmation())
    html += "<form method=post action=/cancel><input type=hidden name=token value='" + token +
            "'><button>Cancel setup</button></form>";
  server.sendHeader("Cache-Control", "no-store");
  server.sendHeader("Referrer-Policy", "no-referrer");
  server.send(status, "text/html; charset=utf-8", html);
}

void SetupPortal::page() {
  if (setup.state() == SetupState::Canceled) {
    sendPage(200, F("<h2>Setup canceled</h2>"
                    "<p>Your Wi-Fi settings haven't changed. You can close this window.</p>"));
    return;
  }
  if (setup.state() == SetupState::Confirming) {
    sendPage(200, F("<h2 style='color:#14643c'>✓ Wi-Fi connected</h2>"
                    "<p>Setup is complete. You can close this window and check the station.</p>"));
    return;
  }
  if (setup.state() == SetupState::Joining) {
    sendPage(200, F("<p role=status>Joining your Wi-Fi…</p><p>This can take about 15 seconds. "
                    "If setup closes, check the station's screen.</p>"), true);
    return;
  }
  String body;
  if (setup.state() == SetupState::JoinFailed)
    body = F("<p role=alert><strong>Couldn't join Wi-Fi</strong>Check the network and password, "
             "then try again. Your saved Wi-Fi hasn't changed.</p>");
  if (setup.state() == SetupState::SaveFailed)
    body = F("<p role=alert><strong>Connected, but couldn't save Wi-Fi</strong>"
             "Your saved Wi-Fi hasn't changed. Please try again.</p>");
  const int count = WiFi.scanComplete();
  if (count == WIFI_SCAN_RUNNING) {
    sendPage(200, body + F("<p role=status>Looking for nearby Wi-Fi…</p>"), true);
    return;
  }
  if (count > 0) {
    body += F("<form method=post action=/join><label>Nearby Wi-Fi<select name=network required>");
    for (int index = 0; index < count; ++index) {
      const String name = WiFi.SSID(index);
      if (name.isEmpty()) continue;
      body += "<option value='" + String(index) + "'>" + escapeHtml(name) + "</option>";
    }
    body += F("</select></label><label>Wi-Fi password<input type=password name=password maxlength=64 "
              "autocomplete=off autocapitalize=none></label><p>Leave blank for an open network. "
              "Joining successfully replaces any previously saved Wi-Fi.</p><input type=hidden name=token value='");
    body += token + "'><button class=primary>Join Wi-Fi</button></form>";
  } else {
    body += F("<p>No nearby Wi-Fi found. Check that your router is on and has 2.4 GHz enabled.</p>");
  }
  body += "<form method=post action=/scan><input type=hidden name=token value='" + token +
          "'><button>Scan again</button></form>";
  sendPage(200, body);
}

void SetupPortal::join() {
  const String indexArg = server.arg("network");
  const long index = indexArg.toInt();
  if (index < 0 || index >= WiFi.scanComplete() || String(index) != indexArg || !server.hasArg("password")) {
    sendPage(400, F("<p>Select a nearby network and <a href=/>try again</a>.</p>"));
    return;
  }
  const String name = WiFi.SSID(index);
  const String password = server.arg("password");
  SetupRadio radio;
  if (!setup.submit(radio, {{name.c_str(), name.length()}, {password.c_str(), password.length()}})) {
    sendPage(400, F("<p>Can't start this connection. <a href=/>Return to setup</a>.</p>"));
    return;
  }
  page();
}

SetupState SetupPortal::poll(const WifiStore& store, bool cancel) {
  SetupRadio radio;
  if (cancel) setup.cancel(radio);
  setup.tick(radio, store);
  const auto state = setup.state();
  if (state == SetupState::Success || state == SetupState::Expired || state == SetupState::Closed) {
    stop();
    return state;
  }
  dns.processNextRequest();
  server.handleClient();
  return state;
}

void SetupPortal::stop() {
  server.stop();
  dns.stop();
  esp_wifi_scan_stop();
  WiFi.scanDelete();
  WiFi.softAPdisconnect();
  WiFi.mode(WIFI_STA);
  secret = "";
  token = "";
}
}
