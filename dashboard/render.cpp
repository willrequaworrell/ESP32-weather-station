#include "render.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace coastal {
namespace {
struct Glyph { unsigned offset; int width, height, left, top, advance; };
struct Font { const uint8_t* pixels; const Glyph* glyphs; };
#include "fonts.h"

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
    text(center - textWidth(slot.localTime, small) / 2, 233, slot.localTime, small, true);
    if (!slot.temperatureAvailable) {
      text(center - textWidth("Unavailable", small) / 2, 257, "Unavailable", small, true);
      return;
    }
    if (slot.icon == Icon::Unavailable) {
      text(center - 27, 258, "?", condition, true);
    } else {
      const HalfSizeInvertedIcon placement{center - 21, 250};
      transform = &placement;
      weatherIcon(slot.icon, 0, 0);
      transform = nullptr;
    }
    const auto degrees = std::to_string(slot.fahrenheit) + "°";
    const auto& font = textWidth(degrees, condition) <= 48 ? condition : heading;
    text(center + 19 - textWidth(degrees, font) / 2, 258, degrees, font, true);
  }

  void daylight(int x, bool rise, const std::string& label, const std::string& time) {
    circle(x, 248, 11, true);
    rectangle(x - 14, 248, 29, 15, false);
    line(x - 18, 248, x + 18, 248, true, 1);
    for (int side : {-1, 1}) {
      line(x + side * 12, 236, x + side * 16, 232, true, 1);
      line(x + side * 15, 242, x + side * 19, 241, true, 1);
      line(x, rise ? 252 : 264, x + side * 5, 258, true, 1);
    }
    line(x, 252, x, 264, true, 1);
    text(x + 29, 233, label, small, true);
    text(x + 29, 259, readingOrDash(time), unit, true);
  }

  void sun(int x, int y) {
    circle(x, y, 14, false);
    for (int ray = 0; ray < 8; ++ray) {
      const double angle = ray * 3.141592653589793 / 4;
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
        for (int offset = -15; offset <= 15; offset += 10)
          line(x - 23, y + offset, x + 23, y + offset, false, 1);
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
  if (dashboard.weatherAvailable) {
    const std::string degrees = std::to_string(dashboard.fahrenheit) + "°";
    const auto& font = Canvas::textWidth(degrees, temperature) <= 105 ? temperature :
                       Canvas::textWidth(degrees, compactTemperature) <= 105 ? compactTemperature : unit;
    canvas.text(24, 105, degrees, font, false);
    canvas.text(29 + Canvas::textWidth(degrees, font), 105, "F", unit, false);
    canvas.weatherIcon(dashboard.icon, 188, 80);
    canvas.text(24, 132, dashboard.condition, condition, false, 247);
  } else {
    canvas.text(24, 105, "--", temperature, false);
    canvas.text(24, 132, "Weather unavailable", condition, false, 247);
  }
  const auto drawExtreme = [&](int baseline, const char* label, const std::string& value) {
    const std::string reading = label + (value.empty() ? std::string("--") : value + "°");
    canvas.text(270 - Canvas::textWidth(reading, heading), baseline, reading, heading, false);
  };
  drawExtreme(65, "H ", dashboard.highF);
  drawExtreme(88, "L ", dashboard.lowF);
  canvas.rectangle(24, 143, 247, 1, false);
  canvas.text(24, 160, "Wind", small, false);
  const std::string wind = dashboard.windFrom.empty() && dashboard.windMph.empty() ? "--" :
      readingOrDash(dashboard.windFrom) + " " + readingOrDash(dashboard.windMph) + " mph";
  canvas.text(24, 179, wind, heading, false);
  canvas.rectangle(151, 151, 1, 31, false);
  canvas.text(166, 160, "UV peak", small, false);
  canvas.text(166, 179, readingOrDash(dashboard.uvPeak), heading, false);
  drawTide(canvas, dashboard.tide);
  canvas.rectangle(12, 199, 768, 2, true);
  canvas.rectangle(417, 207, 1, 57, true);
  canvas.text(12, 214, "Coming hours", heading, true);
  if (dashboard.comingHours.front().localTime.empty()) {
    canvas.text(12, 250, "Forecast unavailable", small, true);
  } else {
    int center = 61;
    for (const auto& slot : dashboard.comingHours) {
      canvas.forecastSlot(slot, center);
      center += 99;
    }
  }
  canvas.text(432, 214, "Daylight", heading, true);
  const char* sunriseLabel = dashboard.sunriseTomorrow ? "Sunrise tomorrow" :
      dashboard.sunset.empty() && !dashboard.sunrise.empty() ? "Sunrise today" : "Sunrise";
  canvas.daylight(457, true, sunriseLabel, dashboard.sunrise);
  canvas.daylight(633, false, "Sunset", dashboard.sunset);
  canvas.text(606, 214, "Weather data: Open-Meteo", small, true);
}
}
