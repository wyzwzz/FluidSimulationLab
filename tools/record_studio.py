"""Capture a silent, chaptered Studio reel from actual Vulkan frames."""

import argparse
import datetime as dt
import json
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# Source frame numbers are at 30 FPS after taking every second 1/60 s step.
# The first time is the pre-roll and the second is the length on the reel.
SHOTS = [
    ("dam", "溃坝回卷", 6, 119, False),
    ("crown", "液滴冲击与皇冠水花", 0, 62, True),
    ("falls", "双渠瀑布", 40, 85, False),
    ("river", "河流绕石", 21, 68, False),
    ("breaker", "海浪越堤", 4, 74, True),
    ("tank", "玻璃水缸", 4, 58, False),
    ("tap", "细水柱注入玻璃杯", 10, 89, False),
    ("honey", "高黏度液体", 18, 69, False),
    ("crate", "木箱落水与漂浮", 0, 100, False),
    ("wheel", "流体与叶轮", 15, 89, False),
    ("smoke", "逆光烟柱", 11, 99, False),
    ("wake", "烟雾绕流", 20, 111, True),
    ("candle", "烛焰", 15, 59, False),
    ("camp", "篝火与火星", 16, 92, False),
    ("torch", "定向火焰喷流", 6, 78, True),
    ("pool", "油池燃烧", 12, 62, False),
    ("room", "室内积烟", 29, 89, True),
    ("oilfire", "流动油面燃烧", 5, 71, False),
    ("boil", "沸腾与冷凝", 35, 114, False),
    ("quench", "水枪灭火、停水与复燃", 0, 390, True),
    ("gallery", "材质与灯光", 0, 48, False),
]


def timestamp(frame):
    ms = round(frame * 1000 / 30)
    return f"{ms // 3600000:02}:{ms // 60000 % 60:02}:{ms // 1000 % 60:02},{ms % 1000:03}"


def encode(args):
    target, exe = args.out.resolve(), args.exe.resolve()
    if not exe.is_file() or not shutil.which("ffmpeg") or not shutil.which("ffprobe"):
        raise RuntimeError("Build FluidLab and install FFmpeg with ffprobe")
    target.mkdir(parents=True, exist_ok=False)
    shots = [shot for shot in SHOTS if not args.scenes or shot[0] in args.scenes]
    parts, subtitles = [], []
    meta = [";FFMETADATA1", "title=Fluid Simulation Lab · Studio"]
    cursor = 0
    ffmpeg = ["ffmpeg", "-hide_banner", "-v", "error", "-nostdin"]
    for i, (scene, title, start, length, stationary) in enumerate(shots, 1):
        print(f"[{i}/{len(shots)}] {scene}", flush=True)
        part = f"{i:02}-{scene}.mp4"
        # Raw captures only live in this invocation's unique temporary folder.
        with tempfile.TemporaryDirectory(prefix="frames-", dir=target) as temporary:
            cmd = [str(exe), "--studio", "--scene", scene, "--quality", args.quality,
                   "--no-ui", "--frames", str(2*(start + length)), "--record", temporary]
            if stationary:
                cmd.append("--stationary")
            if scene == "quench":
                cmd.extend(["--suite", "phase"])
            with (target / f"{scene}.log").open("wb") as log:
                subprocess.run(cmd, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT, check=True)
            if len(list(Path(temporary).glob("take-*.ppm"))) != start + length:
                raise RuntimeError(f"Incomplete frames in {scene}")
            subprocess.run([*ffmpeg, "-framerate", "30", "-start_number", str(start),
                            "-i", str(Path(temporary) / "take-%d.ppm"), "-frames:v", str(length),
                            "-vf", "scale=1920:1080:flags=lanczos:out_color_matrix=bt709,format=yuv420p",
                            "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709",
                            "-an", "-c:v", "libx264", "-preset", "fast", "-crf", "17",
                            "-movflags", "+faststart", part], cwd=target, check=True)
        parts.append(f"file '{part}'")
        end = cursor + length
        subtitles.append(f"{i}\n{timestamp(cursor)} --> {timestamp(end)}\n{title}\n")
        meta.extend(["[CHAPTER]", "TIMEBASE=1/30", f"START={cursor}", f"END={end}", f"title={title}"])
        cursor = end
    (target / "clips.txt").write_text("\n".join(parts) + "\n", encoding="utf-8")
    (target / "captions.srt").write_text("\n".join(subtitles), encoding="utf-8")
    (target / "chapters.txt").write_text("\n".join(meta) + "\n", encoding="utf-8")
    movie = "FluidLab-Studio.mp4"
    subprocess.run([*ffmpeg, "-f", "concat", "-safe", "1", "-i", "clips.txt", "-i", "chapters.txt",
                    "-i", "captions.srt", "-map", "0:v", "-map", "2:s", "-map_metadata", "1",
                    "-map_chapters", "1", "-metadata:s:s:0", "language=zho", "-c:v", "copy",
                    "-c:s", "mov_text", "-movflags", "+faststart", movie], cwd=target, check=True)
    raw = subprocess.check_output(["ffprobe", "-v", "error", "-select_streams", "v:0",
                                   "-show_entries", "stream=width,height,nb_frames,duration:chapter=start_time,end_time",
                                   "-of", "json", movie], cwd=target)
    probe = json.loads(raw)
    (target / "verification.json").write_bytes(raw)
    video = probe["streams"][0]
    if (int(video["nb_frames"]) != cursor or abs(float(video["duration"]) - cursor/30) > .08
            or video["width"] != 1920 or video["height"] != 1080 or len(probe["chapters"]) != len(shots)):
        raise RuntimeError("Video verification failed")
    print(target / movie)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, default=ROOT / "build/FluidLab.exe")
    parser.add_argument("--out", type=Path, default=ROOT / "artifacts" / dt.datetime.now().strftime("film-%Y%m%d-%H%M%S"))
    parser.add_argument("--quality", choices=["live", "cinema"], default="live")
    parser.add_argument("--scenes", nargs="+", choices=[shot[0] for shot in SHOTS])
    encode(parser.parse_args())
