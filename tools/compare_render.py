"""Compare the offline x86 preview renderers without keeping raw movies on disk."""
import csv
import hashlib
import subprocess
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
BASE = ROOT / "versions" / "1.3.0-dev"
FRAME_BYTES = 1280 * 720 * 4


def movie(root, option, frames):
    exe = root / "build" / "tests" / "preview.exe"
    hashes = []
    with subprocess.Popen([str(exe), option], cwd=root, stdout=subprocess.PIPE) as proc:
        try:
            for index in range(frames):
                pixels = proc.stdout.read(FRAME_BYTES)
                if len(pixels) != FRAME_BYTES:
                    raise ValueError(f"{exe} {option}: incomplete frame {index} ({len(pixels)} bytes)")
                hashes.append(hashlib.sha256(pixels).digest())
            if proc.stdout.read(1):
                raise ValueError(f"{exe} {option}: unexpected extra data")
            if proc.wait():
                raise subprocess.CalledProcessError(proc.returncode, proc.args)
        except BaseException:
            proc.kill()
            raise
    return hashes


def main():
    with (BASE / "build" / "frames.csv").open(encoding="utf-8-sig", newline="") as stream:
        reference = list(csv.DictReader(stream))
    if len(reference) != 46 or len({item["Name"] for item in reference}) != 46:
        raise ValueError("Incomplete reference manifest")
    extra = sorted((BASE / "build" / "preview").glob("*-compat*.bmp"))
    if len(extra) != 10:
        raise ValueError("Incomplete compatibility reference")
    reference.extend({"Name": p.name, "Hash": hashlib.sha256(p.read_bytes()).hexdigest()} for p in extra)
    compiled = (ROOT / "build" / "tests" / "preview.exe").stat().st_mtime_ns
    changed = []
    for item in reference:
        path = ROOT / "build" / "preview" / item["Name"]
        if path.stat().st_mtime_ns < compiled:
            raise ValueError(f"Stale preview {path.name}. Rebuild with -Fixtures -Compare130.")
        if hashlib.sha256(path.read_bytes()).hexdigest().upper() != item["Hash"].upper():
            changed.append(item["Name"])
    print(f"Stills: {len(reference) - len(changed)}/{len(reference)} identical. Changed: {changed}", flush=True)
    failed = bool(changed)
    for option, count in (("-team", 600), ("-tips", 960)):
        before = movie(BASE, option, count)
        after = movie(ROOT, option, count)
        different = [i for i in range(count) if before[i] != after[i]]
        print(f"{option}: {count-len(different)}/{count} identical. First differences: {different[:12]}", flush=True)
        failed |= bool(different)
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
