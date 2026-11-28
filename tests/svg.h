// Minimal SVG output for the native tests: line plots and point clouds, no dependencies.
// Plots are for the owner's eyes; the tests' pass/fail comes from numeric checks.
#pragma once
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace svg {

struct Series {
  std::string name, colour;
  std::vector<float> x, y;
};

inline const char* kColours[] = {"#e8a33d", "#4f9fdf", "#7bc96f", "#d9534f", "#a77bd6",
                                 "#5bc0be"};

// A line plot of several series sharing axes.
inline bool LinePlot(const std::string& path, const std::string& title, const std::string& xLabel,
                     const std::string& yLabel, const std::vector<Series>& series) {
  FILE* file = std::fopen(path.c_str(), "w");
  if (!file) return false;
  constexpr float kWidth = 900, kHeight = 420, kLeft = 70, kRight = 180, kTop = 40, kBottom = 50;
  float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
  for (const Series& s : series)
    for (size_t i = 0; i < s.x.size(); ++i) {
      x0 = std::min(x0, s.x[i]), x1 = std::max(x1, s.x[i]);
      y0 = std::min(y0, s.y[i]), y1 = std::max(y1, s.y[i]);
    }
  if (x1 <= x0) x1 = x0 + 1;
  if (y1 <= y0) y1 = y0 + 1;
  const float pad = (y1 - y0) * 0.05f;
  y0 -= pad, y1 += pad;
  auto px = [&](float x) { return kLeft + (x - x0) / (x1 - x0) * (kWidth - kLeft - kRight); };
  auto py = [&](float y) { return kTop + (1 - (y - y0) / (y1 - y0)) * (kHeight - kTop - kBottom); };
  std::fprintf(file,
               "<svg xmlns='http://www.w3.org/2000/svg' width='%.0f' height='%.0f' "
               "font-family='sans-serif' font-size='13'>\n<rect width='100%%' height='100%%' "
               "fill='#141416'/>\n<text x='%.0f' y='24' fill='#eee' font-size='16'>%s</text>\n",
               kWidth, kHeight, kLeft, title.c_str());
  // axes, zero line and tick labels
  std::fprintf(file, "<g stroke='#555' fill='none'><rect x='%.1f' y='%.1f' width='%.1f' height='%.1f'/>",
               kLeft, kTop, kWidth - kLeft - kRight, kHeight - kTop - kBottom);
  if (y0 < 0 && y1 > 0)
    std::fprintf(file, "<line x1='%.1f' y1='%.1f' x2='%.1f' y2='%.1f' stroke-dasharray='4 4'/>",
                 kLeft, py(0), kWidth - kRight, py(0));
  std::fprintf(file, "</g>\n");
  for (int i = 0; i <= 4; ++i) {
    const float x = x0 + (x1 - x0) * i / 4, y = y0 + (y1 - y0) * i / 4;
    std::fprintf(file, "<text x='%.1f' y='%.1f' fill='#aaa' text-anchor='middle'>%.3g</text>\n",
                 px(x), kHeight - kBottom + 18, x);
    std::fprintf(file, "<text x='%.1f' y='%.1f' fill='#aaa' text-anchor='end'>%.3g</text>\n",
                 kLeft - 6, py(y) + 4, y);
  }
  std::fprintf(file,
               "<text x='%.1f' y='%.1f' fill='#ccc' text-anchor='middle'>%s</text>\n"
               "<text x='14' y='%.1f' fill='#ccc' transform='rotate(-90 14 %.1f)' "
               "text-anchor='middle'>%s</text>\n",
               (kLeft + kWidth - kRight) / 2, kHeight - 10, xLabel.c_str(), kHeight / 2,
               kHeight / 2, yLabel.c_str());
  int index = 0;
  for (const Series& s : series) {
    const std::string colour = s.colour.empty() ? kColours[index % 6] : s.colour;
    std::fprintf(file, "<polyline fill='none' stroke='%s' stroke-width='1.6' points='",
                 colour.c_str());
    for (size_t i = 0; i < s.x.size(); ++i) std::fprintf(file, "%.1f,%.1f ", px(s.x[i]), py(s.y[i]));
    std::fprintf(file, "'/>\n<rect x='%.1f' y='%.1f' width='14' height='3' fill='%s'/>"
                       "<text x='%.1f' y='%.1f' fill='#ddd'>%s</text>\n",
                 kWidth - kRight + 12, kTop + 14 + index * 20.0f, colour.c_str(),
                 kWidth - kRight + 32, kTop + 19 + index * 20.0f, s.name.c_str());
    ++index;
  }
  std::fprintf(file, "</svg>\n");
  std::fclose(file);
  return true;
}

struct Dot {
  float x, y, value;  // value 0..1 shades the dot
};
struct Segment {
  float x0, y0, x1, y1;
};

// Points shaded by value, plus line segments (e.g. a lattice before and after displacement).
inline bool Scatter(const std::string& path, const std::string& title, float range,
                    const std::vector<Dot>& dots, const std::vector<Segment>& segments,
                    const std::vector<Segment>& outline) {
  FILE* file = std::fopen(path.c_str(), "w");
  if (!file) return false;
  constexpr float kSize = 640, kMargin = 40;
  auto p = [&](float v) { return kMargin + (v + range) / (2 * range) * (kSize - 2 * kMargin); };
  auto q = [&](float v) { return kSize - p(v); };
  std::fprintf(file,
               "<svg xmlns='http://www.w3.org/2000/svg' width='%.0f' height='%.0f' "
               "font-family='sans-serif' font-size='13'>\n<rect width='100%%' height='100%%' "
               "fill='#141416'/>\n<text x='%.0f' y='24' fill='#eee' font-size='16'>%s</text>\n",
               kSize, kSize, kMargin, title.c_str());
  for (const Segment& s : segments)
    std::fprintf(file, "<line x1='%.1f' y1='%.1f' x2='%.1f' y2='%.1f' stroke='#4f9fdf' "
                       "stroke-width='0.8'/>\n", p(s.x0), q(s.y0), p(s.x1), q(s.y1));
  for (const Dot& d : dots) {
    const int r = int(60 + 195 * d.value), g = int(60 + 120 * d.value), b = int(70 - 40 * d.value);
    std::fprintf(file, "<circle cx='%.1f' cy='%.1f' r='2.2' fill='rgb(%d,%d,%d)'/>\n", p(d.x),
                 q(d.y), r, g, b);
  }
  for (const Segment& s : outline)
    std::fprintf(file, "<line x1='%.1f' y1='%.1f' x2='%.1f' y2='%.1f' stroke='#e8a33d' "
                       "stroke-width='1.4'/>\n", p(s.x0), q(s.y0), p(s.x1), q(s.y1));
  std::fprintf(file, "</svg>\n");
  std::fclose(file);
  return true;
}

}  // namespace svg
