#pragma once

inline void drawTide(Canvas& canvas, const TidePredictions& tide) {
  if (tide.status == TideStatus::Unavailable || tide.feet.empty()) {
    canvas.text(303, 98, "Tide predictions unavailable", small, true);
    return;
  }
  const int highStart = 776 - Canvas::textWidth(tide.nextHigh, heading);
  const int lowStart = 776 - Canvas::textWidth(tide.nextLow, heading);
  const int keyStart = std::min(highStart, lowStart) - 12 - Canvas::textWidth("Next high tide", small);
  canvas.text(keyStart, 51, "Next high tide", small, true);
  canvas.text(keyStart, 70, "Next low tide", small, true);
  canvas.text(highStart, 51, tide.nextHigh, heading, true);
  canvas.text(lowStart, 70, tide.nextLow, heading, true);

  constexpr int left = 304, right = 776, baseline = 176, hours = 18;
  const int first = ((tide.now - tide.start) / 3600 - 4) * 4;
  const auto samples = tide.feet.begin() + first;
  const auto bounds = std::minmax_element(samples, samples + hours * 4 + 1);
  const float span = *bounds.second - *bounds.first;
  if (span <= 0) return;
  const auto start = tide.start + first * TidePredictions::SampleSeconds;
  const int marker = left + std::lround((tide.now - start) * (right - left) / (hours * 3600.0));
  int markerY = 0, last = 0;
  for (int column = left; column <= right; ++column) {
    const float position = (column - left) * hours * 4.0f / (right - left);
    const int index = std::min(static_cast<int>(position), hours * 4 - 1);
    const float feet = samples[index] + (samples[index + 1] - samples[index]) * (position - index);
    const int row = 166 - std::lround(83 * (feet - *bounds.first) / span);
    if (column <= marker) canvas.rectangle(column, row, 1, baseline - row, true);
    if (column > left) canvas.line(column - 1, last, column, row, true, 2);
    if (column == marker) markerY = row;
    last = row;
  }
  canvas.rectangle(left, baseline, right - left + 1, 2, true);
  const int badge = markerY < 112 ? 124 : 87;
  for (int row = std::min(badge + 18, markerY); row < baseline - 3; row += 7)
    canvas.rectangle(marker, row, 2, 4, true);
  canvas.disk(marker, markerY, 7, false);
  canvas.disk(marker, markerY, 5, true);
  for (int radius : {11, 9}) {
    canvas.rectangle(marker - 15, badge + 9 - radius, 30, radius * 2, radius == 9);
    for (int side : {-15, 15}) canvas.disk(marker + side, badge + 9, radius, radius == 9);
  }
  canvas.text(marker - Canvas::textWidth("NOW", small) / 2, badge + 14, "NOW", small, false);
  for (int hour = 0; hour <= hours; hour += 6) {
    const std::time_t instant = start + hour * 3600;
    std::tm local{};
    localtime_r(&instant, &local);
    const auto label = std::to_string((local.tm_hour + 11) % 12 + 1) + (local.tm_hour < 12 ? " AM" : " PM");
    const int width = Canvas::textWidth(label, small);
    const int center = left + hour * (right - left) / hours;
    canvas.text(std::max(left, std::min(right - width, center - width / 2)), 191, label, small, true);
  }
}
