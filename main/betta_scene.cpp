#include "betta_scene.h"
#include "gfx.h"

extern const uint8_t bettaLoopStart[] asm("_binary_betta_loop_bfr_start");
extern const uint8_t bettaLoopEnd[] asm("_binary_betta_loop_bfr_end");

namespace {

constexpr size_t headerSize = 16;
constexpr size_t paletteSize = 256 * sizeof(uint16_t);

uint16_t read16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
}

uint32_t read32(const uint8_t* p) {
  return read16(p) | (static_cast<uint32_t>(read16(p + 2)) << 16);
}

struct Clip {
  uint16_t width, height, left, top, fps, frames;
  uint16_t palette[256];
  const uint8_t* index;
  const uint8_t* data;
  size_t dataSize;
};

Clip loadClip() {
  Clip clip{};
  const size_t size = reinterpret_cast<uintptr_t>(bettaLoopEnd)
                    - reinterpret_cast<uintptr_t>(bettaLoopStart);
  if (size < headerSize + paletteSize || std::memcmp(bettaLoopStart, "BFR1", 4) != 0) return clip;

  clip.width = read16(bettaLoopStart + 4);
  clip.height = read16(bettaLoopStart + 6);
  clip.left = read16(bettaLoopStart + 8);
  clip.top = read16(bettaLoopStart + 10);
  clip.fps = read16(bettaLoopStart + 12);
  clip.frames = read16(bettaLoopStart + 14);
  const size_t indexSize = (static_cast<size_t>(clip.frames) + 1) * sizeof(uint32_t);
  const size_t dataOffset = headerSize + paletteSize + indexSize;
  if (!clip.width || !clip.height || !clip.fps || !clip.frames ||
      clip.left + clip.width > FB_W || clip.top + clip.height > FB_H || dataOffset >= size) {
    return {};
  }

  // The asset stores the palette in display byte order; read into the
  // little-endian framebuffer words without swapping those bytes.
  for (size_t i = 0; i < 256; ++i) {
    clip.palette[i] = read16(bettaLoopStart + headerSize + 2 * i);
  }
  clip.index = bettaLoopStart + headerSize + paletteSize;
  clip.data = bettaLoopStart + dataOffset;
  clip.dataSize = size - dataOffset;
  return clip;
}

const Clip& frameClip() {
  static const Clip clip = loadClip();
  return clip;
}

}  // namespace

uint16_t bettaFrameAt(uint64_t elapsedMs) {
  const Clip& clip = frameClip();
  return clip.frames ? ((elapsedMs * clip.fps) / 1000) % clip.frames : 0;
}

void drawBettaFrame(uint16_t frame) {
  const Clip& clip = frameClip();
  if (frame >= clip.frames) return;

  const size_t first = read32(clip.index + frame * 4);
  const size_t next = read32(clip.index + (frame + 1) * 4);
  if (first >= next || next > clip.dataSize) return;
  const uint8_t* cursor = clip.data + first;
  const uint8_t* end = clip.data + next;

  const size_t pixelCount = static_cast<size_t>(clip.width) * clip.height;
  size_t offset = 0;
  while (cursor < end && offset < pixelCount) {
    const uint8_t tag = *cursor++;
    size_t run = (tag & 0x7f) + 1;
    if (run > pixelCount - offset) return;
    if (tag & 0x80) {
      offset += run;  // The released framebuffer bands are already black.
      continue;
    }
    if (run > static_cast<size_t>(end - cursor)) return;
    while (run != 0) {
      const size_t x = offset % clip.width;
      const size_t room = clip.width - x;
      const size_t n = run < room ? run : room;
      uint16_t* dest = FB + (clip.top + offset / clip.width) * FB_W + clip.left + x;
      for (size_t i = 0; i < n; ++i) dest[i] = clip.palette[*cursor++];
      run -= n;
      offset += n;
    }
  }
}
