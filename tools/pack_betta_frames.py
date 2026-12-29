"""Encode the silent loop as a shared RGB565 palette and indexed frame runs."""

import argparse
from pathlib import Path
from struct import pack

from PIL import Image

WIDTH, HEIGHT = 240, 192
LEFT, TOP = (240 - WIDTH) // 2, (240 - HEIGHT) // 2
FPS = 30
FRAME_BYTES = WIDTH * HEIGHT * 3
PIXELS = WIDTH * HEIGHT


def rgb565(r, g, b):
    return (round(r * 31 / 255) << 11) | (round(g * 63 / 255) << 5) | round(b * 31 / 255)


def encode_runs(indices):
    # Top bit set means skip black pixels. A literal token is followed by
    # palette bytes; each token represents one through 128 pixels.
    data = bytearray()
    pos = 0
    while pos < len(indices):
        black = indices[pos] == 0
        end = pos + 1
        limit = min(len(indices), pos + 128)
        while end < limit and (indices[end] == 0) == black:
            end += 1
        data.append((0x80 if black else 0) | (end - pos - 1))
        if not black:
            data.extend(indices[pos:end])
        pos = end
    return data


def create_palette(raw, count):
    selected = range(0, count, max(1, count // 24))
    contact = Image.new("RGB", (WIDTH, HEIGHT * len(selected)))
    for y, index in enumerate(selected):
        begin = index * FRAME_BYTES
        contact.paste(Image.frombytes("RGB", (WIDTH, HEIGHT), raw[begin:begin + FRAME_BYTES]), (0, y * HEIGHT))
    quantized = contact.quantize(colors=255)
    colors = quantized.getpalette()
    used = sorted(index for _, index in quantized.getcolors())
    distinct = dict.fromkeys(tuple(colors[i * 3:i * 3 + 3]) for i in used)
    distinct.pop((0, 0, 0), None)
    entries = [(0, 0, 0), *distinct][:256]
    entries.extend([entries[-1]] * (256 - len(entries)))
    palette = Image.new("P", (1, 1))
    palette.putpalette([channel for color in entries for channel in color])
    return palette, [rgb565(*entry) for entry in entries]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--preview", type=Path)
    args = parser.parse_args()
    raw = args.input.read_bytes()
    count, remainder = divmod(len(raw), FRAME_BYTES)
    if remainder or not 1 <= count <= 65535:
        raise SystemExit(f"Expected whole {WIDTH}x{HEIGHT} RGB frames")

    palette, colors = create_palette(raw, count)
    display_palette = [
        ((color >> 11) * 255 // 31, ((color >> 5) & 63) * 255 // 63, (color & 31) * 255 // 31)
        for color in colors
    ]
    rgb_palette = [channel for color in display_palette for channel in color]
    encoded = bytearray()
    offsets = [0]
    previews = []
    durations = []
    for frame in range(count):
        start = frame * FRAME_BYTES
        image = Image.frombytes("RGB", (WIDTH, HEIGHT), raw[start:start + FRAME_BYTES])
        indexed = image.quantize(palette=palette, dither=Image.Dither.NONE)
        indices = indexed.tobytes()
        assert len(indices) == PIXELS
        encoded.extend(encode_runs(indices))
        offsets.append(len(encoded))
        if args.preview:
            indexed.putpalette(rgb_palette)
            full = Image.new("RGB", (240, 240))
            full.paste(indexed.convert("RGB"), (LEFT, TOP))
            previews.append(full)
            durations.append(round((frame + 1) * 1000 / FPS) - round(frame * 1000 / FPS))

    image = bytearray(pack("<4s6H", b"BFR1", WIDTH, HEIGHT, LEFT, TOP, FPS, count))
    image.extend(pack(">256H", *colors))
    image.extend(pack(f"<{count + 1}I", *offsets))
    image.extend(encoded)
    args.output.write_bytes(image)
    if args.preview:
        previews[0].save(args.preview, lossless=True, method=2, loop=0,
                         save_all=True, append_images=previews[1:], duration=durations)
    print(f"{count} frames, {FPS} fps, {len(image):,} bytes")


if __name__ == "__main__":
    main()
