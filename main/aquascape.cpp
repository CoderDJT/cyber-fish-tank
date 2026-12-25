#include "aquascape.h"
#include "fastmath.h"
#include "gfx.h"

extern const uint8_t rockGarden[] asm("_binary_rock_garden_rgb565_start");
extern const uint8_t prismDriftwood[] asm("_binary_prism_driftwood_rgb565_start");

namespace {

AquascapeView view = AquascapeView::Planted;
float lightPhase = 0.0f;

void drawSandCaustics(int y, uint16_t* row) {
  if (y < 172 || y >= 224) return;

  const float depth = static_cast<float>(y - 172) / 52.0f;
  const int halfWidth = 5 + static_cast<int>(depth * 5.0f);
  const int peak = view == AquascapeView::Planted ? 4 : 2;
  for (int ribbon = 0; ribbon < 3; ++ribbon) {
    const float phase = lightPhase + ribbon * 1.9f;
    const int center = 55 + ribbon * 63
      + static_cast<int>(16.0f * fsin(phase + depth * 3.8f)
                         + 6.0f * fsin(phase * 2.0f - depth * 4.0f));

    for (int delta = -halfWidth; delta <= halfWidth; ++delta) {
      const int lift = (halfWidth - std::abs(delta)) * peak / halfWidth;
      if (lift == 0) continue;

      uint16_t& stored = row[center + delta];
      const uint16_t color = sw16(stored);
      const int red = color >> 11;
      const int green = (color >> 5) & 63;
      // Light the pale gravel without drawing stripes through shadows or moss.
      if (red < 9 || green < 18 || green > red * 2 + 12) continue;
      stored = sw16(add565(color, lift, lift * 2, (lift + 1) / 2));
    }
  }
}

}  // namespace

void setAquascapeView(AquascapeView next) { view = next; }

void beginAquascapeFrame(uint32_t timeMs) {
  constexpr uint32_t periodMs = 12000;
  lightPhase = static_cast<float>(timeMs % periodMs) * (2.0f * M_PI / periodMs);
}

void drawAquascapeBand(int y0, int y1) {
  const uint8_t* photo = view == AquascapeView::Planted ? rockGarden : prismDriftwood;
  constexpr size_t rowBytes = FB_W * sizeof(uint16_t);
  // The embedded data is already in panel byte order. Each released DMA band
  // gets a clean backdrop before its bubbles and fish are composited.
  std::memcpy(FB + static_cast<size_t>(y0) * FB_W, photo + static_cast<size_t>(y0) * rowBytes,
              static_cast<size_t>(y1 - y0) * rowBytes);
  for (int y = y0; y < y1; ++y) {
    gDirtyLo[y] = FB_W;
    gDirtyHi[y] = 0;
    drawSandCaustics(y, FB + static_cast<size_t>(y) * FB_W);
  }
}
