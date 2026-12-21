#pragma once
#include "dashboard.h"
#include "diagnostics.h"
#include <array>
#include <cstdint>

namespace coastal {
constexpr int Width = 792;
constexpr int Height = 272;
using Bitmap = std::array<uint8_t, Width * Height / 8>;
void renderDashboard(Bitmap& bitmap, const Dashboard& dashboard, const std::string& homeLocation);
void renderDiagnostics(Bitmap& bitmap, const DiagnosticsRows& rows);
}
