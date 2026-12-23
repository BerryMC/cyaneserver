#!/usr/bin/env python3
"""Extract vanilla 1.12.2 advancement JSON assets from server.jar."""

import sys
import zipfile
from pathlib import Path, PurePosixPath

ROOT = Path(__file__).resolve().parent.parent
PREFIX = "assets/minecraft/advancements/"


def main() -> int:
    jar = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "jars/vanilla/server.jar"
    if not jar.exists():
        print(f"找不到 {jar}", file=sys.stderr)
        return 1

    out_root = ROOT / PREFIX
    written = 0
    with zipfile.ZipFile(jar) as archive:
        for name in archive.namelist():
            if not name.startswith(PREFIX) or not name.endswith(".json"):
                continue

            relative = PurePosixPath(name[len(PREFIX) :])
            if relative.is_absolute() or ".." in relative.parts or "\\" in name:
                continue

            target = out_root.joinpath(*relative.parts)
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(archive.read(name))
            written += 1

    print(f"{written} 个进度定义 -> {out_root}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
