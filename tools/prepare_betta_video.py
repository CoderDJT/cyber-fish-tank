"""Frame and prepare a silent betta clip for the aquarium's RGB565 packer."""

import argparse
import math
from pathlib import Path

import cv2
import numpy as np

from pack_betta_frames import FPS, HEIGHT, WIDTH


def read_frames(path, start, end):
    capture = cv2.VideoCapture(str(path))
    try:
        source_fps = capture.get(cv2.CAP_PROP_FPS)
        source_frames = capture.get(cv2.CAP_PROP_FRAME_COUNT)
        if not source_fps or not 0 <= start < end <= source_frames / source_fps:
            raise ValueError("Could not read the requested video interval")

        samples = np.rint((start + np.arange(round((end - start) * FPS)) / FPS)
                          * source_fps).astype(int)
        if not len(samples):
            raise ValueError("The selected interval contains no output frames")
        capture.set(cv2.CAP_PROP_POS_FRAMES, int(samples[0]))
        source_index = samples[0] - 1
        for sample in samples:
            while source_index < sample:
                success, frame = capture.read()
                if not success:
                    raise ValueError(f"Could not decode frame {source_index + 1}")
                source_index += 1
            yield frame
    finally:
        capture.release()


def isolate_fish(frame):
    brightness = frame.max(axis=2)
    contours, _ = cv2.findContours((brightness >= 35).astype(np.uint8),
                                   cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_SIMPLE)
    if not contours:
        raise ValueError("No fish silhouette found in the selected frame")
    fish = max(contours, key=cv2.contourArea)
    x, y, width, height = cv2.boundingRect(fish)
    if cv2.contourArea(fish) < 100 or x == 0 or y == 0 or (
        x + width == frame.shape[1] or y + height == frame.shape[0]
    ):
        raise ValueError("The fish is missing or touches the source frame edge")

    # Leave room for translucent fins, while excluding isolated particles.
    mask = np.zeros(frame.shape[:2], dtype=np.uint8)
    cv2.drawContours(mask, [fish], -1, 255, cv2.FILLED)
    kernel = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (9, 9))
    alpha = cv2.GaussianBlur(cv2.dilate(mask, kernel), (5, 5), 0) / 255
    black_level = np.clip((brightness.astype(np.float32) - 12) / 23, 0, 1)
    keyed = (frame * (alpha * black_level)[..., None]).astype(np.uint8)
    return keyed, (x, y, width, height)


def frame_clip(raw_frames, keep_camera=False):
    foregrounds, bounds = zip(*(isolate_fish(frame) for frame in raw_frames))
    bounds = np.asarray(bounds, dtype=np.float32)
    sizes = bounds[:, 2:]
    positions = bounds[:, :2] + sizes / 2
    if keep_camera:
        # One crop for the whole shot preserves the filmed path and body angle.
        shot_center = (bounds[:, :2].min(axis=0) + (bounds[:, :2] + sizes).max(axis=0)) / 2
        centers = np.broadcast_to(shot_center, positions.shape)
    else:
        centers = cv2.GaussianBlur(positions, (1, 11), 2)
    half_extents = (sizes / 2 + np.abs(positions - centers)).max(axis=0)
    scale = min((WIDTH - 20) / (2 * half_extents[0]),
                (HEIGHT - 12) / (2 * half_extents[1]))
    middle = np.array([WIDTH / 2, HEIGHT / 2], dtype=np.float32)
    for foreground, center in zip(foregrounds, centers):
        x, y = middle - center * scale
        transform = np.float32([[scale, 0, x], [0, scale, y]])
        framed = cv2.warpAffine(foreground, transform, (WIDTH, HEIGHT), flags=cv2.INTER_LINEAR)
        yield cv2.cvtColor(framed, cv2.COLOR_BGR2RGB)


def blend_loop(frames, overlap):
    if overlap <= 1 or 2 * overlap >= len(frames):
        raise ValueError("The loop overlap must be at least two frames and smaller than half the clip")
    grid = np.stack(np.meshgrid(np.arange(WIDTH), np.arange(HEIGHT)), axis=-1).astype(np.float32)
    tracker = cv2.DISOpticalFlow_create(cv2.DISOPTICAL_FLOW_PRESET_MEDIUM)
    for index in range(overlap):
        t = index / (overlap - 1)
        previous, following = frames[index - overlap], frames[index]
        if index == 0:
            yield previous
            continue
        if index == overlap - 1:
            yield following
            continue

        # Align the overlapping fin outlines before dissolving so the rim
        # does not appear twice when the clip loops.
        mix = t * t * (3 - 2 * t)
        previous_gray = cv2.cvtColor(previous, cv2.COLOR_RGB2GRAY)
        following_gray = cv2.cvtColor(following, cv2.COLOR_RGB2GRAY)
        forward = tracker.calc(previous_gray, following_gray, None)
        backward = tracker.calc(following_gray, previous_gray, None)
        aligned_previous = cv2.remap(previous, grid - mix * forward, None, cv2.INTER_LINEAR)
        aligned_following = cv2.remap(following, grid - (1 - mix) * backward, None, cv2.INTER_LINEAR)
        yield cv2.addWeighted(aligned_previous, 1 - mix, aligned_following, mix, 0)
    yield from frames[overlap:-overlap]


def fade_loop(frames, fade_frames):
    if fade_frames <= 1 or 2 * fade_frames >= len(frames):
        raise ValueError("The fade must be at least two frames and smaller than half the clip")
    for index, frame in enumerate(frames):
        edge = min(index, len(frames) - 1 - index)
        if edge >= fade_frames:
            yield frame
        else:
            t = edge / (fade_frames - 1)
            yield cv2.convertScaleAbs(frame, alpha=t * t * (3 - 2 * t))


def pass_by_edges(frames, edge_frames):
    if not 1 < edge_frames < len(frames) / 2:
        raise ValueError("The clip is too short for separate entrance and exit")

    first_x, _, first_width, _ = cv2.boundingRect(frames[0].max(axis=2))
    last_x, _, _, _ = cv2.boundingRect(frames[-1].max(axis=2))
    entry_start = -first_x - first_width - 2
    exit_end = WIDTH - last_x + 2
    positions = np.arange(WIDTH, dtype=np.float32)
    edge_distance = np.minimum(positions, WIDTH - 1 - positions)
    edge_opacity = np.minimum(1, edge_distance / 10)[None, :, None]

    def place(frame, offset):
        transform = np.float32([[1, 0, offset], [0, 1, 0]])
        shifted = cv2.warpAffine(frame, transform, (WIDTH, HEIGHT), flags=cv2.INTER_LINEAR)
        return np.rint(shifted * edge_opacity).astype(np.uint8)

    # Play all source frames in order. Ease the extra horizontal movement
    # to zero at the joins with the fixed shot, and reset while offscreen.
    progress = np.linspace(0, 1, edge_frames)
    yield from frames[edge_frames:-edge_frames]
    for frame, t in zip(frames[-edge_frames:], progress):
        yield place(frame, exit_end * t ** 2)
    for frame, t in zip(frames[:edge_frames], progress):
        yield place(frame, entry_start * (1 - t) ** 2)


def swim_clip(frames):
    """Carry the real fin movement around an oval and turn at both ends."""
    origin = np.float32([(WIDTH - 1) / 2, (HEIGHT - 1) / 2])
    route_frames = len(frames) * 2
    for index in range(route_frames):
        phase = math.tau * index / route_frames
        sine, cosine = math.sin(phase), math.cos(phase)
        position = origin + [42 * sine, 16 * cosine + 2 * math.sin(2 * phase)]
        heading = cosine / math.hypot(cosine, .48 * sine)
        # The body narrows as it turns but retains some width viewed head-on.
        foreshorten = math.hypot(.24, math.sqrt(1 - .24 ** 2) * heading)
        tilt = 14 * sine * heading
        scale = .70 + .045 * cosine
        pose = cv2.getRotationMatrix2D(tuple(origin), tilt, scale)[:, :2]
        pose[:, 0] *= foreshorten
        pose[:, 1] *= .76 + .24 * heading ** 2
        frame = frames[(index - route_frames // 4) % len(frames)]

        def project(direction):
            basis = pose.copy()
            basis[:, 0] *= direction
            transform = np.column_stack((basis, position - basis @ origin))
            return cv2.warpAffine(frame, transform, (WIDTH, HEIGHT), flags=cv2.INTER_LINEAR)

        # Only interpolate the two sides during a brief, nearly end-on turn.
        right = min(1, max(0, .5 + heading / .66))
        if right == 1:
            yield project(1)
        elif right == 0:
            yield project(-1)
        else:
            mix = right * right * (3 - 2 * right)
            yield cv2.addWeighted(project(-1), 1 - mix, project(1), mix, 0)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("video", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--start", required=True, type=float)
    parser.add_argument("--end", required=True, type=float)
    parser.add_argument("--overlap", type=int, default=12)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--swim", action="store_true", help="Swim across the screen and turn back")
    modes.add_argument("--keep-camera", action="store_true", help="Keep the filmed position and fade at the cut")
    modes.add_argument("--pass-through", action="store_true", help="Enter from the left and exit on the right")
    args = parser.parse_args()
    frames = list(frame_clip(read_frames(args.video, args.start, args.end),
                             keep_camera=args.keep_camera or args.pass_through))
    if args.pass_through:
        clip = list(pass_by_edges(frames, round(1.8 * FPS)))
    elif args.keep_camera:
        clip = list(fade_loop(frames, args.overlap))
        # Enter the scene with the fish visible and keep the fade at the loop cut.
        clip = clip[args.overlap:] + clip[:args.overlap]
    else:
        clip = list(blend_loop(frames, args.overlap))
    playback = swim_clip(clip) if args.swim else iter(clip)
    with args.output.open("wb") as output:
        for frame in playback:
            output.write(frame.tobytes())
    count = 2 * len(clip) if args.swim else len(clip)
    print(f"Prepared {count} frames at {FPS} fps")


if __name__ == "__main__":
    main()
