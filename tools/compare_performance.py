"""Compare paired FluidLab --accept captures. Requires only the Python standard library."""

import argparse
import csv
import math
from pathlib import Path
from statistics import mean

MODES = ("coupled", "water", "fire", "3d", "2d")


def load(folder):
    with (folder / "timings.csv").open(encoding="utf-8") as source:
        rows = list(csv.DictReader(source))
    if [int(r["frame"]) for r in rows] != list(range(140, 400)):
        raise ValueError(f"{folder}: expected frames 140 through 399")
    times = {key: [float(r[key]) for r in rows] for key in rows[0] if key != "frame"}
    if not all(math.isfinite(t) and t >= 0 for samples in times.values() for t in samples):
        raise ValueError(f"{folder}: invalid timings")
    wall = sorted(times.pop("wall_ms"))
    stages = {key: mean(values) for key, values in times.items()}
    if not stages or mean(wall) == 0 or sum(stages.values()) == 0:
        raise ValueError(f"{folder}: missing timing data")
    return dict(fps=1000 / mean(wall), wall=mean(wall), p95=wall[246],
                gpu=sum(stages.values()), **stages)


def canvas(path):
    # The 340 px panel includes live counters. Keep the full simulation area.
    with path.open("rb") as image:
        magic = image.readline()
        width, height = map(int, image.readline().split())
        if magic != b"P6\n" or image.readline() != b"255\n" or width <= 340 or height <= 0:
            raise ValueError(f"{path}: unexpected PPM header")
        data = image.read()
    if len(data) != width * height * 3:
        raise ValueError(f"{path}: truncated PPM")
    stride = width * 3
    return width, height, [data[i:i + stride - 340 * 3] for i in range(0, len(data), stride)]


def images(folder, mode):
    # The final 3D screenshot uses wall-clock dt. The 2D run stays fixed throughout.
    return {p.name for p in folder.glob("frame-*.ppm")
            if mode == "2d" or p.stem != "frame-1799"}


def compare_images(before, after, mode):
    names = images(before, mode)
    if not names or names != images(after, mode):
        raise ValueError(f"{mode}: mismatched or missing screenshots")
    peak = total = channels = 0
    for name in sorted(names):
        a = canvas(before / name)
        b = canvas(after / name)
        if a[:2] != b[:2]:
            raise ValueError(f"{name}: mismatched screen sizes")
        for row_a, row_b in zip(a[2], b[2]):
            channels += len(row_a)
            if row_a != row_b:
                for x, y in zip(row_a, row_b):
                    if x != y:
                        delta = abs(x - y)
                        peak = max(peak, delta)
                        total += delta
    return len(names), peak, total / channels


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", help="directory prefix, e.g. artifacts/m9-base")
    parser.add_argument("after", help="directory prefix, e.g. artifacts/m9-release")
    parser.add_argument("--mode", choices=MODES, action="append")
    parser.add_argument("--max-channel-error", type=int, default=1)
    args = parser.parse_args()
    failed = False
    for mode in args.mode or MODES:
        before, after = (Path(f"{prefix}-{mode}") for prefix in (args.before, args.after))
        a, b = load(before), load(after)
        if a.keys() != b.keys():
            raise ValueError(f"{mode}: mismatched stages")
        count, peak, mae = compare_images(before, after, mode)
        print(f"{mode}: {count} captures, max RGB error {peak}, mean {mae:.7f}")
        failed |= peak > args.max_channel_error
        for name in a:
            change = f"{b[name]/a[name]-1:+.1%}" if a[name] else "-"
            print(f"  {name:20} {a[name]:9.4f} -> {b[name]:9.4f}  {change:>8}")
    return int(failed)


if __name__ == "__main__":
    raise SystemExit(main())
