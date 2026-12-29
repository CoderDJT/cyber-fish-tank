#include "sdkconfig.h"
#if CONFIG_AQUARIUM_NETWORK

#include "clock_faces.h"
#include "fastmath.h"
#include "gfx.h"
#include "esp_heap_caps.h"

#include <algorithm>

namespace {
constexpr float tau = 6.2831853f;
constexpr auto ice = rgb565(234, 255, 255);
constexpr auto mint = rgb565(58, 255, 213);
constexpr auto coral = rgb565(255, 105, 54);

void dot(float x, float y, float r, uint16_t color, float alpha = 1) {
  circleOutlineAA(x, y, r * .5f, r, color, alpha);
}

// Single-stroke numerals, in a 10 x 18 grid. Each pair encodes x and y
// (A..S). A space lifts the pen. Round joins also work at subpixel sizes.
constexpr const char* digits[] = {
  "2A8A:C:Q8S2S0Q0C2A", "0E5A5S", "0C2A8A:C:H8J2J0L0S:S",
  "0A8A:C:H8J4J 8J:L:Q8S0S", "0A0J:J 8A8S", ":A0A0J8J:L:Q8S0S",
  "9A2A0C0Q2S8S:Q:L8J0J", "0A:A3S", "2A8A:C:H8J2J0H0C2A 2J0L0Q2S8S:Q:L8J",
  ":J2J0H0C2A8A:C:Q8S1S"
};

void digit(int n, float x, float y, float scale, float width, uint16_t color, float slant = 0) {
  bool down = false;
  float px = 0, py = 0;
  for (auto p = digits[n]; *p;) {
    if (*p == ' ') { ++p; down = false; continue; }
    const float dx = *p++ - '0' - 5;
    const float dy = *p++ - 'A' - 9;
    const float xx = x + (dx - dy * slant) * scale;
    const float yy = y + dy * scale;
    if (down) lineAA(px, py, xx, yy, width, color, 1);
    dot(xx, yy, width * .5f, color);
    px = xx;
    py = yy;
    down = true;
  }
}

void digital(const std::tm& t, bool sunset) {
  const int values[] = {t.tm_hour / 10, t.tm_hour % 10, t.tm_min / 10, t.tm_min % 10};
  const float scale = sunset ? 3.25f : 2.85f;
  for (int i = 0; i < 4; i++) {
    const float x = 120 + (i < 2 ? -1 : 1) * scale * ((i == 0 || i == 3) ? 23 : 9);
    digit(values[i], x, sunset ? 70 : 120, scale, sunset ? 6.9f : 5.8f,
          sunset ? 0xffff : (i < 2 ? ice : mint), sunset ? .16f : 0);
  }
}

// Black pixels contribute no image to the prism. Keep the thin blue rim
// local to each stroke, including at the maximum 10 px panel inset.
void glassDigits(const std::tm& t) {
  std::memset(FB, 0, FB_W * FB_H * sizeof(*FB));
  const int values[] = {t.tm_hour / 10, t.tm_hour % 10, t.tm_min / 10, t.tm_min % 10};
  const int centers[] = {38, 88, 152, 202};
  for (int i = 0; i < 4; ++i) {
    const int x = centers[i];
    constexpr float scale = 3.4f;
    digit(values[i], x, 120, scale, 15, rgb565(0, 12, 32));
    digit(values[i], x, 120, scale, 11, rgb565(0, 48, 88));
    digit(values[i], x, 120, scale, 8, rgb565(0, 172, 232));
    digit(values[i], x, 120, scale, 6, ice);
  }
  // Tint the bright core only, leaving the rest of the frame pure black.
  for (int y = 84; y < 156; ++y) {
    const int mix = (y - 84) * 32 / 72;
    for (int x = 12; x < 228; ++x) {
      auto& pixel = FB[y * FB_W + x];
      const auto color = sw16(pixel);
      // Only the core contains red. Use it as coverage at antialiased edges.
      const int coverage = color >> 11;
      if (coverage) pixel = sw16(blend565(color, rgb565(56, 220, 255), mix * coverage / (ice >> 11)));
    }
  }
}

void stars(int height) {
  uint32_t seed = 134;
  auto random = [&seed]() { seed = seed * 1664525u + 1013904223u; return seed >> 16; };
  for (int i = 0; i < 90; ++i) {
    const int x = random() % FB_W, y = random() % height;
    px_blend(x, y, ice, 6 + random() % 22);
    if (i % 15 == 0) {
      for (int d : {-1, 1}) {
        px_blend(x + d, y, ice, 10);
        px_blend(x, y + d, ice, 10);
      }
    }
  }
}

// Ordered quantization softens banding without adding temporal noise.
uint16_t shade(int x, int y, int r, int g, int b) {
  constexpr int offsets[] = {0, 4, 1, 5, 6, 2, 7, 3, 1, 5, 0, 4, 7, 3, 6, 2};
  const int d = offsets[(x & 3) + 4 * (y & 3)];
  return rgb565(r + d, g + d / 2, b + d);
}

void horizon() {
  // A striped solar disk behind two irregular mountain ridges.
  for (int x = 0; x < FB_W; ++x) {
    const int dx = x - 120;
    const int rear = 154 - std::abs(dx) / 4 + int(6 * fsin(x * .10f) + 3 * fsin(x * .27f));
    const int front = 166 - std::abs(dx) / 5 + int(5 * fsin(x * .14f) + 2 * fsin(x * .41f));
    for (int y = 0; y < FB_H; ++y) {
      const int dy = y - 147;
      const int d2 = dx * dx + dy * dy;
      const int glow = std::max(0, 90 - d2 / 85);
      uint16_t c;
      if (y >= 164) {
        c = shade(x, y, 15 + (240 - y) / 2, 4, 44 + (240 - y) / 2);
      } else if (y >= front) {
        c = rgb565(23, 8, 58);
      } else if (y >= rear) {
        c = rgb565(106, 24, 134);
      } else if (d2 < 40 * 40 && (y < 126 || y % 7 > (y - 126) / 10)) {
        c = rgb565(255, 234 - (y - 107) * 4, 98 + y - 107);
      } else {
        c = shade(x, y, 10 + y * y / 180 + glow, 5 + glow / 4, 41 + y / 2 + glow / 3);
      }
      FB[y * FB_W + x] = sw16(c);
    }
  }
  stars(96);
  for (int i = -12; i <= 12; i++) {
    lineAA(120 + i * 7, 164, 120 + i * 46, 240, 1.2f, 0x935f, .86f);
  }
  fb_hline(0, FB_W, 164, 0xfacb);
}

void radial(float tick, float start, float end, float width, uint16_t color) {
  const float dx = fsin(tick * tau / 60), dy = -fcos(tick * tau / 60);
  lineAA(120 + start * dx, 120 + start * dy, 120 + end * dx, 120 + end * dy, width, color, 1);
}

void dial(bool analog) {
  for (int y = 0; y < FB_H; ++y) {
    for (int x = 0; x < FB_W; ++x) {
      const int r2 = (x - 120) * (x - 120) + (y - 120) * (y - 120);
      const int light = std::max(0, 90 - std::abs(10500 - r2) / 42);
      const int depth = std::max(0, 11000 - r2) / 200;
      const auto c = analog ? shade(x, y, 2, 10 + depth + light / 3, 24 + depth + light / 3)
                            : shade(x, y, 4 + light / 6, 4 + light / 4, 20 + light + depth / 2);
      FB[y * FB_W + x] = sw16(c);
    }
  }
  if (!analog) {
    stars(FB_H);
    for (int i = 0; i < 60; ++i) radial(i, i % 5 ? 96 : 92, 99, i % 5 ? 1 : 2, 0x6dff);
    circleOutlineAA(120, 120, 104, 3, 0x3251, 1);
    for (int x : {68, 149}) {
      fb_hline(x, x + 23, 173, 0x56be);
      fb_hline(x + 5, x + 18, 177, 0x3376);
    }
    return;
  }
  circleOutlineAA(120, 120, 106, 1.6f, 0x4ebc, 1);
  circleOutlineAA(120, 120, 87, 1, 0x44f7, .65f);
  for (int i = 0; i < 60; ++i) {
    const bool hour = i % 5 == 0;
    radial(i, hour ? 90 : 97, 102, hour ? 4 : 1.6f, hour ? ice : 0x5f7c);
  }
  digit(1, 113, 50, 1, 2.5f, ice);
  digit(2, 127, 50, 1, 2.5f, ice);
  digit(3, 191, 120, 1, 2.5f, ice);
  digit(6, 120, 190, 1, 2.5f, ice);
  digit(9, 49, 120, 1, 2.5f, ice);
  // A small wave motif below the twelve o'clock marker.
  for (int row = 0; row < 3; ++row) {
    for (int x = -20; x < 20; ++x) {
      const float y = 76 + row * 5;
      lineAA(120 + x, y + 2 * fsin(x * .31f), 121 + x, y + 2 * fsin((x + 1) * .31f),
             2, mint, .95f - row * .24f);
    }
  }
}

void orbit(float seconds) {
  for (int i = 0; i < 180; ++i) {
    const float t = i / 3.f;
    if (t >= seconds) break;
    const auto c = blend565(0x909f, mint, i * 32 / 180);
    const float a = t * tau / 60, b = std::min(t + .36f, seconds) * tau / 60;
    lineAA(120 + 104 * fsin(a), 120 - 104 * fcos(a), 120 + 104 * fsin(b), 120 - 104 * fcos(b), 4, c, 1);
  }
  const float x = 120 + 104 * fsin(seconds * tau / 60), y = 120 - 104 * fcos(seconds * tau / 60);
  dot(x, y, 7, mint, .3f);
  dot(x, y, 4, ice);
  digit(int(seconds) / 10, 110, 174, 1.24f, 3, ice);
  digit(int(seconds) % 10, 130, 174, 1.24f, 3, ice);
}

}  // namespace

void drawClockHands(const std::tm& t, float seconds) {
  const float minutes = t.tm_min + seconds / 60;
  const float hours = (t.tm_hour % 12) * 5 + minutes / 12;
  radial(hours, -8, 48, 10, 0x0084);
  radial(hours, -6, 47, 7, ice);
  radial(minutes, -9, 79, 7, 0x0084);
  radial(minutes, -7, 78, 4.5f, mint);
  radial(seconds, -19, 91, 2, coral);
  dot(120, 120, 6, coral);
  dot(120, 120, 3, 0x0845);
}

void drawClockFace(ClockFace face, const std::tm& time, float seconds) {
  // Only the moving layers need repainting at 12.5 Hz. Cache a single
  // background in external RAM and redraw directly if allocation fails.
  constexpr size_t bytes = FB_W * FB_H * sizeof(*FB);
  static auto cache = static_cast<uint16_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  static int cachedKey = -1;
  const int key = 1440 * int(face) + time.tm_hour * 60 + time.tm_min;
  const bool sunset = face == ClockFace::Sunset;
  if (cache && key == cachedKey) {
    std::memcpy(FB, cache, bytes);
  } else {
    if (face == ClockFace::Glass) {
      glassDigits(time);
    } else {
      if (sunset) horizon();
      else dial(face == ClockFace::Tide);
      if (face != ClockFace::Tide) digital(time, sunset);
    }
    if (cache) {
      std::memcpy(cache, FB, bytes);
      cachedKey = key;
    }
  }
  if (face == ClockFace::Tide) return;
  const float pulse = .75f + .25f * fcos(seconds * tau);
  if (face == ClockFace::Glass) {
    for (int y : {106, 134}) {
      dot(120, y, 7, 0x0291, pulse);
      dot(120, y, 4.5f, 0x47ff, pulse);
      dot(120, y, 3, ice, pulse);
    }
    return;
  }
  for (int s : {-1, 1}) dot(120 - (sunset ? s * 2 : 0), (sunset ? 70 : 120) + s * 12, 4,
                            sunset ? 0xfcec : mint, pulse);
  if (sunset) {
    for (int i = 0; i < 7; ++i) {
      const float k = (i + seconds - int(seconds)) / 7;
      const float y = 165 + k * k * 76;
      lineAA(0, y, FB_W, y, 1 + k, 0xf21c, .85f);
    }
  } else {
    orbit(seconds);
  }
}
#endif
