#!/usr/bin/env python3
"""从原版 server.jar 提取 loot_tables 资产到 assets/minecraft/loot_tables。

用法：python3 tools/extract_loot_tables.py [server.jar 路径]
默认读 jars/vanilla/server.jar。已存在的同名文件会被覆盖（资产以 jar 为准）。
"""

import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PREFIX = "assets/minecraft/loot_tables/"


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
            target = ROOT / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(archive.read(name))
            written += 1

    print(f"{written} 张战利品表 -> {out_root}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
