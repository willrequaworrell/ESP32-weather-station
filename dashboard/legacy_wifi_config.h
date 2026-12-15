#pragma once
#include "saved_wifi.h"

namespace config {
#ifndef DASHBOARD_HAS_WIFI_NETWORKS
constexpr coastal::WifiNetwork WifiNetworks[] = {{WifiSsid, WifiPassword}};
#endif
static_assert(sizeof(WifiNetworks) > 0, "Configure at least one Wi-Fi network");
}
