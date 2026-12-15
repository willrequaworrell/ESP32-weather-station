#pragma once
#include "saved_wifi.h"

#define DASHBOARD_HAS_WIFI_NETWORKS
namespace config {
constexpr coastal::WifiNetwork WifiNetworks[] = {
    {"YOUR_HOTSPOT_SSID", "YOUR_HOTSPOT_PASSWORD"},
    {"YOUR_WIFI_SSID", "YOUR_WIFI_PASSWORD"},
};
constexpr char HomeLocation[] = "Fogland Beach · Tiverton, RI";
constexpr double Latitude = 0.0;
constexpr double Longitude = 0.0;
constexpr char TimeZone[] = "EST5EDT,M3.2.0/2,M11.1.0/2";
constexpr unsigned RefreshSeconds = 300;
}
