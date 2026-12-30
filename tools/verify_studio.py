"""Exercise real Vulkan rendering, inspect captures, and export per-scene measurements."""

import argparse
import base64
import csv
import datetime as dt
import hashlib
import json
import math
import re
import shutil
import statistics
import struct
import subprocess
import sys
import zlib
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


@dataclass(frozen=True)
class Case:
    name: str
    scene: str
    frames: int
    suite: str = "all"
    options: tuple = ()


def fixtures(folder):
    """Tiny textured glTF and RGBE panorama that exercise the actual importers."""
    folder.mkdir(exist_ok=True)

    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    def uri(mime_type, data):
        return "data:" + mime_type + ";base64," + base64.b64encode(data).decode("ascii")

    color_a, color_b = bytes((28, 84, 192)), bytes((247, 181, 68))
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">2I5B", 2, 2, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(b"\0" + color_a + color_b + b"\0" + color_b + color_a))
    png += chunk(b"IEND", b"")
    vertices, uv = bytearray(), bytearray()
    for axis in range(3):
        for side in (-1, 1):
            for x, y in [(-1, -1), (1, -1), (1, 1), (-1, -1), (1, 1), (-1, 1)]:
                v = [0.0] * 3
                v[axis] = side
                v[(axis + 1) % 3] = x * side
                v[(axis + 2) % 3] = y
                vertices += struct.pack("<3f", *v)
                uv += struct.pack("<2f", (x + 1) / 2, (y + 1) / 2)
    blob = vertices + uv
    doc = {
        "asset": {"version": "2.0"},
        "scene": 0, "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "scale": [0.45, 1, 0.35]}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "TEXCOORD_0": 1}, "material": 0}]}],
        "buffers": [{"byteLength": len(blob), "uri": uri("application/octet-stream", blob)}],
        "bufferViews": [{"buffer": 0, "byteLength": len(vertices)},
                        {"buffer": 0, "byteOffset": len(vertices), "byteLength": len(uv)}],
        "accessors": [{"bufferView": 0, "type": "VEC3", "componentType": 5126, "count": 36,
                       "min": [-1, -1, -1], "max": [1, 1, 1]},
                      {"bufferView": 1, "type": "VEC2", "componentType": 5126, "count": 36}],
        "materials": [{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0},
                                                "metallicFactor": 0.2, "roughnessFactor": 0.42}}],
        "images": [{"uri": uri("image/png", png)}], "textures": [{"source": 0}]
    }
    model, hdr = folder / "column.gltf", folder / "courtyard.hdr"
    model.write_text(json.dumps(doc), encoding="utf-8")
    rgb = bytearray(b"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 16 +X 32\n")
    for y in range(16):
        for x in range(32):
            rgb.extend((148, 185, 221, 128 if y < 9 else 126) if (x, y) != (9, 5) else (255, 189, 113, 134))
    hdr.write_bytes(rgb)
    return ("--gltf", str(model.resolve()), "--hdri", str(hdr.resolve()))


def acceptance(folder):
    assets = fixtures(folder / "assets")
    catalog = (ROOT / "shaders/studio/catalog.inc").read_text(encoding="utf-8")
    scenes = re.findall(r'^SCENE\(\d+,\s*\w+,\s*"(\w+)"', catalog, re.M)
    if len(scenes) < 21:
        raise RuntimeError("Incomplete scene catalog")
    for scene in scenes:
        if scene in {"dam", "crate", "wheel", "crown", "falls", "tap"}:
            yield Case(scene, scene, 241, "liquid")
        elif scene == "tank":
            yield Case(scene, scene, 161, "optics")
        elif scene in {"boil", "quench", "oilfire"}:
            yield Case(scene, scene, 781 if scene == "quench" else 541, "phase")
        elif scene == "camp":
            yield Case(scene, scene, 181, "oxygen")
        elif scene == "gallery":
            yield Case(scene, scene, 46, "lighting")
        elif scene in {"smoke", "room", "wake", "river", "honey"}:
            yield Case(scene, scene, 241, "liquid")
        else:
            yield Case(scene, scene, 121)
    yield Case("controls", "tank", 191, "controls")
    yield Case("switch", "dam", 504, "switch")
    # Exercise sustained presentation and feedback without capture stalls.
    yield Case("dam-live", "dam", 3600, "realtime", ("--validate",))
    yield Case("uncoupled", "quench", 221, "control")
    yield Case("adaptive", "dam", 171, "adapt")
    yield Case("flip", "dam", 121, options=("--flip",))
    yield Case("software-water", "dam", 121, options=("--software",))
    yield Case("sync", "dam", 121, options=("--sync",))
    yield Case("full-projection", "dam", 121, options=("--full-steps", "--kernel", "linear", "--cycles", "2"))
    yield Case("regrid", "smoke", 199, "regrid", ("--gas-size", "256"))
    yield Case("small", "smoke", 121, options=("--gas-size", "128"))
    yield Case("large", "camp", 121, options=("--quality", "cinema", "--gas-size", "256"))
    yield Case("very-large", "smoke", 121, options=("--quality", "cinema", "--gas-size", "384"))
    yield Case("two-million", "dam", 121, options=("--particles", "2097152"))
    yield Case("four-million", "dam", 121, options=("--quality", "cinema"))
    yield Case("eight-million", "dam", 121, options=("--quality", "cinema", "--particles", "8388608"))
    yield Case("packed-adapt", "dam", 171, "adapt", ("--quality", "cinema"))
    yield Case("budget-impact", "dam", 241, "liquid",
               ("--quality", "cinema", "--particles", "8388608", "--step-rate", "30",
                "--dynamic", "--adaptive-particles"))
    yield Case("large-step", "dam", 121, options=("--quality", "cinema", "--step-rate", "30"))
    for medium in ["milk", "oil", "mud"]:
        yield Case(medium, "tap", 121, options=("--medium", medium))
    yield Case("import", "gallery", 46, "lighting", assets)
    yield Case("fallback", "gallery", 46, "lighting", ("--software", *assets))
    yield Case("collider", "tank", 121, "collider", assets)


def benchmarks(count, realtime=False, adaptive=False):
    for name, scene, args in [
        ("live-1m", "dam", ()), ("live-2m", "dam", ("--particles", "2097152")),
        ("live-smoke", "smoke", ()), ("live-fire", "camp", ()), ("live-mixed", "quench", ()),
        ("live-boiler", "boil", ()), ("live-oil", "oilfire", ()),
        ("cinema-4m", "dam", ()), ("cinema-8m", "dam", ("--particles", "8388608")),
        ("cinema-smoke", "smoke", ()), ("cinema-384", "smoke", ("--gas-size", "384")),
        ("cinema-fire", "camp", ()), ("cinema-mixed", "quench", ()),
    ]:
        quality = name.split("-")[0]
        if adaptive:
            args += ("--dynamic",)
            if scene not in {"smoke", "camp"}:
                args += ("--adaptive-particles",)
        yield Case(name, scene, count, "realtime" if realtime else "benchmark", ("--quality", quality, *args))


def fire_fraction(pixels, w, h):
    """Sample the centre of the shot, excluding the nozzle and illuminated rim."""
    bright, total = 0, 0
    for y in range(h // 4, 7 * h // 10, 3):
        row = pixels[(y * w + w // 3) * 3:(y * w + 2 * w // 3) * 3]
        r, g, b = row[::9], row[1::9], row[2::9]
        bright += sum(red > 165 and red - blue > 64 and green > 44
                      for red, green, blue in zip(r, g, b))
        total += len(r)
    return bright / total


def check_images(folder, case, result):
    captures = sorted(folder.glob("frame-*.ppm"))
    if case.suite in {"benchmark", "realtime", "switch"}:
        if captures:
            raise RuntimeError("Unexpected capture during continuous rendering")
        return 0
    if not captures:
        raise RuntimeError("No screenshots")
    signatures, warm = set(), {}
    for path in captures:
        with path.open("rb") as image:
            magic = image.readline()
            w, h = map(int, image.readline().split())
            maximum = image.readline()
            pixels = image.read()
        if magic != b"P6\n" or maximum != b"255\n" or len(pixels) != w*h*3:
            raise RuntimeError(f"Invalid capture {path.name}")
        # Sparse stride coprime to the RGB pixel size. All-black diagnostic
        # passes can otherwise slip through with perfectly finite GPU output.
        values = pixels[::227]
        if max(values) - min(values) < 10 or statistics.pstdev(values) < 1.5:
            raise RuntimeError(f"Empty or uniform capture {path.name}")
        signatures.add(hashlib.sha256(values).digest())
        if case.name in {"oilfire", "quench", "uncoupled"}:
            warm[int(path.stem.split("-")[1])] = fire_fraction(pixels, w, h)
    if warm:
        result["warm_fraction"] = dict(sorted(warm.items()))
    if case.name == "oilfire" and warm[178] < .1:
        raise RuntimeError("Oil reaction is not visible above the free surface")
    if case.name == "uncoupled" and warm[220] < .4 * warm[93]:
        raise RuntimeError("Uncoupled control lost the visible flame")
    if case.name == "quench":
        if warm[93] < .04 or warm[220] > warm[93] * .25:
            raise RuntimeError("Expected a bright flame followed by visible suppression")
        if max(warm[540], warm[660], warm[780]) <= max(.002, warm[325] * 3):
            raise RuntimeError("No visible reignition after the flow stops")
    if len(signatures) < 2:
        raise RuntimeError("Identical captures across the whole case")
    return len(captures)


def metrics(folder, case):
    with (folder / "timings.csv").open(encoding="ascii", newline="") as table:
        reader = csv.DictReader(table)
        if len(set(reader.fieldnames)) != len(reader.fieldnames):
            raise RuntimeError('Non-unique profiling column names')
        data = list(reader)
    if [int(row["frame"]) for row in data] != list(range(case.frames)):
        raise RuntimeError("Incomplete sequence of GPU measurements")
    if any(int(row["invalid"]) or int(row["overflow"]) for row in data):
        raise RuntimeError("Non-finite values or capacity overflow")
    samples = [r for r in data if int(r["valid"])]
    result = dict(samples=len(samples))
    if case.suite == "switch":
        scenes = [row["scene"] for row in data]
        changes = sum(a != b for a, b in zip(scenes, scenes[1:]))
        if changes != 42 or len(set(scenes)) != 21 or scenes[-1] != case.scene:
            raise RuntimeError(f"Incomplete scene menu traversal ({changes} changes)")
        # Every switch restarts timing warmup. Check the raw frames directly.
        if any(not (0 < float(row["gpu_ms"]) < math.inf) for row in data):
            raise RuntimeError("Invalid GPU timing across scene change")
        result.update(frames=len(data), scene_changes=changes, scenes=len(set(scenes)))
    for name in ("wall", "gpu"):
        values = sorted(float(row[name + "_ms"]) for row in samples)
        if any(not math.isfinite(x) or x <= 0 for x in values):
            raise RuntimeError("Invalid frame timings")
        if values:
            result[name + "_mean_ms"] = round(statistics.mean(values), 3)
            result[name + "_p95_ms"] = round(values[math.ceil(.95 * len(values)) - 1], 3)
    for key in ("bytes", "heap_usage", "primary", "white_particles", "bricks"):
        value = max(int(row[key]) for row in data)
        if key in ("bytes", "heap_usage"):
            result[key + "_MiB"] = round(value / 2**20, 1)
        else:
            result[key] = value
    if case.suite in {"benchmark", "realtime"}:
        if len(samples) != case.frames - 30:
            raise RuntimeError("Unexpected benchmark warmup or frame count")
        high = "cinema" in case.options
        w, h, fps, mib = (2560, 1440, 30, 10240) if high else (1920, 1080, 60, 6144)
        if "--dynamic" not in case.options and any(
                (int(row["width"]), int(row["height"])) != (w, h) for row in samples):
            raise RuntimeError("Resolution changed during a fixed-size benchmark")
        result["min_width"] = min(int(row["width"]) for row in samples)
        result["gas_sizes"] = sorted({int(row["gas_size"]) for row in samples})
        result["min_primary"] = min(int(row["primary"]) for row in samples)
        result["fps"] = round(1000 / result["wall_mean_ms"], 1)
        result["target_fps"] = fps
        result["simulated_seconds"] = round(sum(float(r["step_s"]) for r in samples), 3)
        result["elapsed_seconds"] = round(sum(float(r["wall_ms"]) for r in samples) / 1000, 3)
        result["simulation_ratio"] = round(result["simulated_seconds"] / result["elapsed_seconds"], 3)
        result["meets_mean"] = result["wall_mean_ms"] <= 1000 / fps
        result["meets_p95"] = result["wall_p95_ms"] <= 1000 / fps
        result["meets_memory"] = result["heap_usage_MiB"] <= mib if result["heap_usage_MiB"] else None
    return result


def run_case(exe, root, case):
    folder = root / case.name
    folder.mkdir()
    command = [str(exe), "--studio", "--scene", case.scene, "--frames", str(case.frames),
               "--suite", case.suite, "--accept", str(folder), *case.options]
    if case.suite not in {"benchmark", "realtime"}:
        command.append("--validate")
    if case.name not in {"controls", "switch", "dam-live"}:
        command.append("--no-ui")
    (folder / "command.json").write_text(json.dumps(command, indent=2), encoding="utf-8")
    log = folder / "run.log"
    with log.open("wb") as output:
        status = subprocess.run(command, cwd=ROOT, stdout=output, stderr=subprocess.STDOUT, timeout=600)
    text = log.read_text(encoding="utf-8", errors="replace")
    if status.returncode or "errors 0 warnings 0 status 0" not in text or " FAIL" in text:
        reasons = [line for line in text.splitlines() if line.endswith(" FAIL")]
        code = status.returncode
        if code > 0x7fffffff or code < 0:
            code = f"0x{code & 0xffffffff:08X}"
        raise RuntimeError(f"exit {code}, {', '.join(reasons) or 'see run.log'}")
    result = metrics(folder, case)
    result["captures"] = check_images(folder, case, result)
    result["checks"] = text.count(" PASS")
    result["rt"] = "Studio RT 1" in text
    result["async"] = "schedule async" in text
    return result


def compare_paths(folder):
    # Both renders are deterministic static geometry. Allow small floating
    # point differences at silhouettes and coincident triangle boundaries.
    delta = []
    for frame in (13, 28, 43):
        images = []
        for name in ("import", "fallback"):
            raw = (folder / name / f"frame-{frame}.ppm").read_bytes()
            images.append(raw.split(b"\n", 3)[3][::97])
        if len(images[0]) != len(images[1]):
            raise RuntimeError("Hardware and software render sizes differ")
        delta.append(round(statistics.mean(abs(a-b) for a, b in zip(*images)), 4))
    if max(delta) > 4.0:
        raise RuntimeError(f"Static renderers disagree. RGB byte MAE {delta}")
    return delta


def run(args):
    exe = args.exe.resolve()
    if not exe.is_file():
        raise FileNotFoundError(exe)
    folder = args.out.resolve()
    folder.mkdir(parents=True, exist_ok=False)
    summary = {
        "timestamp_utc": dt.datetime.now(dt.timezone.utc).isoformat(),
        "executable_sha256": hashlib.sha256(exe.read_bytes()).hexdigest(),
        "cases": {},
        "failures": {}
    }
    validator = shutil.which("spirv-val")
    modules = sorted((exe.parent / "shaders/studio").glob("*.spv"))
    if not modules:
        raise FileNotFoundError("No Studio shaders next to FluidLab")
    shader_hash = hashlib.sha256()
    for module in modules:
        shader_hash.update(module.name.encode())
        shader_hash.update(module.read_bytes())
        if validator:
            subprocess.run([validator, "--target-env", "vulkan1.3", str(module)], check=True)
    summary["spirv_sha256"] = shader_hash.hexdigest()
    summary["spirv_validated"] = len(modules) if validator else 0
    cases = []
    if args.group in {"all", "acceptance"}:
        cases.extend(acceptance(folder))
    if args.group in {"performance", "realtime", "all"}:
        cases.extend(benchmarks(args.frames, args.group == "realtime", args.adaptive))
    if args.group == "stress":
        heavy = ("--quality", "cinema", "--particles", "8388608", "--gas-size", "384")
        cases = [Case("fixed-combined", "boil", args.frames, "benchmark", heavy),
                 Case("dynamic-combined", "boil", args.frames, "benchmark", (*heavy, "--dynamic"))]
    if args.only:
        unknown = set(args.only) - {case.name for case in cases}
        if unknown:
            raise ValueError(f"Unknown cases {sorted(unknown)}")
        cases = [case for case in cases if case.name in args.only]
    print(f"{len(cases)} cases in {folder}", flush=True)
    results, failures = summary["cases"], summary["failures"]

    def save():
        (folder / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")

    for index, case in enumerate(cases, 1):
        print(f"[{index}/{len(cases)}] {case.name}", end=" ", flush=True)
        try:
            result = results[case.name] = run_case(exe, folder, case)
            if case.suite in {"benchmark", "realtime"}:
                print(f'{result["fps"]} FPS, P95 {result["wall_p95_ms"]} ms, heap {result["heap_usage_MiB"]} MiB',
                      flush=True)
                if args.strict and "--validate" not in case.options and not (result["meets_p95"] and result["meets_memory"]):
                    failures[case.name] = "P95 or memory target not met"
            else:
                print(f'{result["checks"]} checks, {result["captures"]} captures', flush=True)
        except (ValueError, OSError, RuntimeError, subprocess.SubprocessError) as exc:
            failures[case.name] = str(exc)
            print(exc, flush=True)
        save()
    if "import" in results and "fallback" in results:
        try:
            summary["static_rgb_mae"] = compare_paths(folder)
        except RuntimeError as exc:
            failures["import-comparison"] = str(exc)
    save()
    print(f"Summary {folder / 'summary.json'}")
    if failures:
        print(failures, file=sys.stderr)
    return int(bool(failures))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--exe", type=Path, default=ROOT / "build/FluidLab.exe")
    p.add_argument("--out", type=Path, default=ROOT / "artifacts" / dt.datetime.now().strftime("studio-%Y%m%d-%H%M%S"))
    p.add_argument("--group", choices=("acceptance", "performance", "realtime", "stress", "all"), default="all")
    p.add_argument("--only", nargs="+", help="Run named cases only")
    p.add_argument("--frames", type=int, default=420, help="Frames per benchmark including 30 warm-up frames")
    p.add_argument("--adaptive", action="store_true", help="Use dynamic resolution and liquid particle budgets in realtime tests")
    p.add_argument("--strict", action="store_true", help="Fail on performance P95 or memory target misses")
    options = p.parse_args()
    if options.adaptive and options.group != "realtime":
        p.error("--adaptive requires --group realtime")
    if options.frames <= 30:
        p.error("Benchmarks must include at least one sample after warmup")
    sys.exit(run(options))
