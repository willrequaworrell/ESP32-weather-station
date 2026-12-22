#include "render.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace coastal {
namespace {
struct Glyph { unsigned offset; int width, height, left, top, advance; };
struct Font { const uint8_t* pixels; const Glyph* glyphs; };
#include "fonts.h"
constexpr double Pi = 3.141592653589793;

std::string readingOrDash(const std::string& reading) {
  return reading.empty() ? "--" : reading;
}

class Canvas {
  Bitmap& bitmap;
  struct HalfSizeInvertedIcon { int x, y; };
  const HalfSizeInvertedIcon* transform = nullptr;
public:
  explicit Canvas(Bitmap& data) : bitmap(data) { bitmap.fill(0); }

  void pixel(int x, int y, bool black) {
    if (transform) {
      if (x % 2 || y % 2) return;
      x = transform->x + x / 2;
      y = transform->y + y / 2;
      black = !black;
    }
    if (x < 0 || x >= Width || y < 0 || y >= Height) return;
    auto& byte = bitmap[y * (Width / 8) + x / 8];
    const uint8_t mask = 0x80 >> (x % 8);
    if (black) byte |= mask; else byte &= ~mask;
  }

  void rectangle(int x, int y, int width, int height, bool black) {
    for (int row = y; row < y + height; ++row)
      for (int col = x; col < x + width; ++col) pixel(col, row, black);
  }

  void disk(int x, int y, int radius, bool black) {
    for (int row = -radius; row <= radius; ++row)
      for (int col = -radius; col <= radius; ++col)
        if (row * row + col * col <= radius * radius) pixel(x + col, y + row, black);
  }

  void line(int x, int y, int endX, int endY, bool black, int radius = 0) {
    const int steps = std::max(std::abs(endX - x), std::abs(endY - y));
    if (!steps) { disk(x, y, radius, black); return; }
    for (int step = 0; step <= steps; ++step)
      disk(x + (endX - x) * step / steps, y + (endY - y) * step / steps, radius, black);
  }

  void circle(int x, int y, int radius, bool black) {
    disk(x, y, radius, black);
    disk(x, y, radius - 3, !black);
  }

  void roundedCard(int x, int y, int width, int height) {
    constexpr int radius = 7;
    rectangle(x + radius, y, width - radius * 2, height, true);
    rectangle(x, y + radius, width, height - radius * 2, true);
    disk(x + radius, y + radius, radius, true);
    disk(x + width - radius - 1, y + radius, radius, true);
    disk(x + radius, y + height - radius - 1, radius, true);
    disk(x + width - radius - 1, y + height - radius - 1, radius, true);
  }

  static int glyphIndex(const std::string& text, size_t& index) {
    const unsigned char ch = text[index++];
    if (ch >= 32 && ch <= 126) return ch - 32;
    if (ch == 0xc2 && index < text.size()) {
      const unsigned char next = text[index++];
      if (next == 0xb0) return 95;
      if (next == 0xb7) return 96;
    }
    return '?' - 32;
  }

  static int textWidth(const std::string& text, const Font& font) {
    int width = 0;
    for (size_t i = 0; i < text.size();) width += font.glyphs[glyphIndex(text, i)].advance;
    return width;
  }

  void centeredCaption(int center, const std::string& value, int width, const Font& preferred, const Font& fallback) {
    const auto& font = textWidth(value, preferred) <= width ? preferred : fallback;
    text(center - textWidth(value, font) / 2, 131, value, font, false);
  }

  void text(int x, int baseline, const std::string& value, const Font& font, bool black, int maxWidth = Width) {
    const int limit = x + maxWidth;
    for (size_t i = 0; i < value.size();) {
      const auto& glyph = font.glyphs[glyphIndex(value, i)];
      if (x + std::max(glyph.advance, glyph.left + glyph.width) > limit) break;
      for (int row = 0; row < glyph.height; ++row) {
        for (int col = 0; col < glyph.width; ++col) {
          const int bit = row * glyph.width + col;
          if (font.pixels[glyph.offset + bit / 8] & (0x80 >> (bit % 8)))
            pixel(x + glyph.left + col, baseline + glyph.top + row, black);
        }
      }
      x += glyph.advance;
    }
  }

  void forecastSlot(const ForecastSlot& slot, int center) {
    text(center - textWidth(slot.localTime, small) / 2, 226, slot.localTime, small, true);
    if (!slot.temperatureAvailable && slot.icon == Icon::Unavailable) {
      text(center - textWidth("Unavailable", small) / 2, 250, "Unavailable", small, true);
      return;
    }
    if (slot.icon == Icon::Unavailable) {
      text(center - 27, 251, "?", condition, true);
    } else {
      const HalfSizeInvertedIcon placement{center - 21, 243};
      transform = &placement;
      weatherIcon(slot.icon, 0, 0);
      transform = nullptr;
    }
    const auto degrees = slot.temperatureAvailable ? std::to_string(slot.fahrenheit) + "°" : "--";
    const auto& font = textWidth(degrees, condition) <= 48 ? condition : heading;
    text(center + 19 - textWidth(degrees, font) / 2, 251, degrees, font, true);
  }

  void moon(int x, int y, double phase) {
    if (!(phase >= 0 && phase <= 1)) {
      rectangle(x - 6, y - 1, 13, 3, true);
      return;
    }
    const double projection = std::cos(phase * 2 * Pi);
    for (int row = -15; row <= 15; ++row) {
      const double edge = projection * std::sqrt(225 - row * row);
      for (int col = -15; col <= 15; ++col) {
        const int squared = row * row + col * col;
        if (squared <= 15.4 * 15.4 && (squared > 13.4 * 13.4 || (phase <= .5 ? col : -col) < edge))
          pixel(x + col, y + row, true);
      }
    }
  }

  void sun(int x, int y) {
    circle(x, y, 14, false);
    for (int ray = 0; ray < 8; ++ray) {
      const double angle = ray * Pi / 4;
      line(x + std::lround(19 * std::cos(angle)), y + std::lround(19 * std::sin(angle)),
           x + std::lround(24 * std::cos(angle)), y + std::lround(24 * std::sin(angle)), false, 1);
    }
  }

  void cloud(int x, int y) {
    disk(x - 15, y + 5, 12, false);
    disk(x, y - 4, 17, false);
    disk(x + 17, y + 5, 12, false);
    rectangle(x - 15, y + 5, 33, 12, false);
    disk(x - 15, y + 5, 9, true);
    disk(x, y - 4, 14, true);
    disk(x + 17, y + 5, 9, true);
    rectangle(x - 15, y + 2, 33, 12, true);
  }

  void weatherIcon(Icon icon, int x, int y) {
    switch (icon) {
      case Icon::Sun: sun(x, y); break;
      case Icon::Moon: disk(x, y, 22, false); disk(x + 10, y - 10, 21, true); break;
      case Icon::PartlyCloudy: sun(x - 10, y - 10); cloud(x + 5, y + 7); break;
      case Icon::PartlyCloudyNight:
        disk(x - 12, y - 12, 19, false);
        disk(x - 4, y - 20, 18, true);
        cloud(x + 5, y + 7);
        break;
      case Icon::Cloud: cloud(x, y); break;
      case Icon::Fog:
        cloud(x, y - 6);
        rectangle(x - 30, y + 3, 62, 10, true);
        line(x - 29, y + 8, x + 9, y + 8, false, 2);
        line(x + 17, y + 8, x + 25, y + 8, false, 2);
        line(x - 17, y + 16, x + 29, y + 16, false, 2);
        line(x - 25, y + 24, x + 5, y + 24, false, 2);
        break;
      case Icon::Rain: case Icon::Snow: case Icon::Thunder:
        cloud(x, y - 12);
        if (icon == Icon::Thunder) {
          line(x + 4, y + 5, x - 6, y + 18, false, 2);
          line(x - 6, y + 18, x + 5, y + 18, false, 2);
          line(x + 5, y + 18, x - 5, y + 31, false, 2);
        } else {
          for (int offset = -16; offset <= 16; offset += 16) {
            if (icon == Icon::Rain) line(x + offset, y + 10, x + offset - 5, y + 23, false, 1);
            else {
              line(x + offset - 5, y + 18, x + offset + 5, y + 18, false, 1);
              line(x + offset, y + 13, x + offset, y + 23, false, 1);
              line(x + offset - 3, y + 14, x + offset + 3, y + 22, false);
              line(x + offset + 3, y + 14, x + offset - 3, y + 22, false);
            }
          }
        }
        break;
      case Icon::Unavailable: break;
    }
  }
};
#include "tide_graph.h"
}

void renderDiagnostics(Bitmap& bitmap, const DiagnosticsRows& rows) {
  Canvas canvas(bitmap);
  canvas.rectangle(0, 0, Width, 37, true);
  canvas.text(16, 25, "Station diagnostics", heading, false);
  const std::string back = "Tap MENU to return";
  canvas.text(Width - 16 - Canvas::textWidth(back, heading), 25, back, heading, false);
  for (size_t index = 0; index < rows.size(); ++index)
    canvas.text(16, 60 + 24 * index, rows[index], heading, true, Width - 32);
}

void renderDashboard(Bitmap& bitmap, const Dashboard& dashboard, const std::string& homeLocation) {
  Canvas canvas(bitmap);
  std::string freshness;
  if (!dashboard.timeAvailable) freshness = "Waiting for clock";
  else {
    freshness = dashboard.weatherWarning();
    if (!dashboard.tide.now || dashboard.tideStale) {
      if (!freshness.empty()) freshness += " · ";
      freshness += dashboard.tideStale ? "Tides stale" : "No tides";
    }
  }
  canvas.text(12, 19, homeLocation, heading, true, 270);
  canvas.text(396 - Canvas::textWidth(freshness, small) / 2, 19, freshness, small, true);
  canvas.text(780 - Canvas::textWidth(dashboard.localDateTime, small), 19, dashboard.localDateTime, small, true);
  canvas.rectangle(12, 27, 768, 2, true);
  canvas.roundedCard(12, 36, 271, 154);
  constexpr int temperatureCenter = 84, conditionCenter = 212, maxDigitsWidth = 84;
  if (dashboard.weatherAvailable) {
    const auto digits = std::to_string(dashboard.fahrenheit);
    struct TemperatureStyle { const Font& font; int unitBaseline; };
    const auto style = Canvas::textWidth(digits, temperature) <= maxDigitsWidth ? TemperatureStyle{temperature, 77} :
                       Canvas::textWidth(digits, compactTemperature) <= maxDigitsWidth ? TemperatureStyle{compactTemperature, 91} :
                       TemperatureStyle{displayTime, 105};
    const int width = Canvas::textWidth(digits, style.font);
    const int left = temperatureCenter - (width + Canvas::textWidth("°F", displayTime)) / 2;
    canvas.text(left, 105, digits, style.font, false);
    canvas.text(left + width, style.unitBaseline, "°F", displayTime, false);
  } else {
    canvas.centeredCaption(temperatureCenter, "--", 97, condition, heading);
  }
  canvas.weatherIcon(dashboard.icon, conditionCenter, 79);
  canvas.centeredCaption(conditionCenter, readingOrDash(dashboard.condition), 119, condition, heading);
  const auto extreme = [](const std::string& value) { return value.empty() ? "--" : value + "°"; };
  const auto range = "H " + extreme(dashboard.highF) + "   L " + extreme(dashboard.lowF);
  canvas.centeredCaption(temperatureCenter, range, 120, rangeFont, small);
  canvas.rectangle(24, 143, 247, 1, false);
  canvas.text(24, 161, "Wind", heading, false);
  const std::string wind = dashboard.windFrom.empty() && dashboard.windMph.empty() ? "--" :
      readingOrDash(dashboard.windFrom) + " " + readingOrDash(dashboard.windMph) + " mph";
  canvas.text(24, 179, wind, heading, false);
  canvas.rectangle(151, 151, 1, 31, false);
  canvas.text(166, 161, "UV peak", heading, false);
  canvas.text(166, 179, readingOrDash(dashboard.uvPeak), heading, false);
  drawTide(canvas, dashboard.tide);
  canvas.rectangle(12, 199, 768, 2, true);
  canvas.rectangle(420, 210, 1, 53, true);
  if (dashboard.comingHours.front().localTime.empty()) {
    canvas.text(12, 242, "Forecast unavailable", small, true);
  } else {
    int center = 63;
    for (const auto& slot : dashboard.comingHours) {
      canvas.forecastSlot(slot, center);
      center += 102;
    }
  }
  const auto centered = [&](int center, int baseline, const std::string& value, const Font& font) {
    canvas.text(center - Canvas::textWidth(value, font) / 2, baseline, value, font, true);
  };
  constexpr int labelY = 224;
  centered(496, labelY, "Sunrise", heading);
  centered(630, labelY, "Sunset", heading);
  centered(743, labelY, "Moon", heading);
  centered(496, labelY + 32, readingOrDash(dashboard.sunrise), daylightTime);
  centered(630, labelY + 32, readingOrDash(dashboard.sunset), daylightTime);
  canvas.moon(743, 246, dashboard.moonPhase);
}

void renderLoading(Bitmap& bitmap, bool connected) {
  Canvas canvas(bitmap);
  const char* title = connected ? "Wi-Fi connected" : "Worrell Weather Station";
  const char* message = connected ? "Loading weather and tides..." : "Connecting to Wi-Fi...";
  canvas.text((Width - Canvas::textWidth(title, displayTime)) / 2, 125, title, displayTime, true);
  canvas.text((Width - Canvas::textWidth(message, condition)) / 2, 166, message, condition, true);
}

void renderWifiSetup(Bitmap& bitmap, const std::string& ssid, const std::string& secret,
                     const char* address, int qrSize, void* qr,
                     bool (*qrBlack)(void*, int, int), const char* notice) {
  Canvas canvas(bitmap);
  if (ssid.empty()) {
    canvas.text(28, 85, "Wi-Fi Setup is closed", displayTime, true);
    canvas.text(28, 131, "Hold MENU for 3 seconds to try again.", rangeFont, true);
    return;
  }
  canvas.text(266, 43, notice ? notice : "Worrell Weather Station", displayTime, true);
  canvas.text(266, 76, notice ? "Saved Wi-Fi unchanged. Retry on your phone or rescan." :
              "Scan the code with your iPhone Camera, then tap Join.", rangeFont, true);
  canvas.text(266, 105, std::string("No setup page? Open Safari: http://") + address, rangeFont, true);
  canvas.text(266, 146, "Or open Settings > Wi-Fi and join:", rangeFont, true);
  canvas.text(266, 180, ssid, condition, true);
  canvas.text(266, 213, "Password: " + secret, condition, true);
  canvas.text(266, 252, "Tap MENU to cancel setup.", rangeFont, true);
  constexpr int Scale = 6;
  for (int row = 0; row < qrSize; ++row)
    for (int col = 0; col < qrSize; ++col)
      if (qrBlack(qr, col, row)) canvas.rectangle(28 + col * Scale, 32 + row * Scale, Scale, Scale, true);
}
}
