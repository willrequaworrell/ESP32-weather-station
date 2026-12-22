#pragma once
#include "dashboard.h"
#include "diagnostics.h"
#include <array>
#include <cstdint>

namespace coastal {
constexpr int Width = 792;
constexpr int Height = 272;
using Bitmap = std::array<uint8_t, Width * Height / 8>;
void renderLoading(Bitmap& bitmap, bool connected);
void renderDashboard(Bitmap& bitmap, const Dashboard& dashboard, const std::string& homeLocation);
void renderWifiSetup(Bitmap& bitmap, const std::string& ssid, const std::string& secret,
                     const char* address, int qrSize, void* qr,
                     bool (*qrBlack)(void*, int, int), const char* notice = nullptr);
void renderDiagnostics(Bitmap& bitmap, const DiagnosticsRows& rows);
}
