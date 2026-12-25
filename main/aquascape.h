#pragma once

#include <cstdint>

enum class AquascapeView { Planted, Prism };

void setAquascapeView(AquascapeView view);

// Sample one animation time for the entire frame, including all DMA bands.
void beginAquascapeFrame(uint32_t timeMs);
void drawAquascapeBand(int y0, int y1);
