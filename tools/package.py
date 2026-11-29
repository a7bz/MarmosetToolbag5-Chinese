"""Assemble the delivery folder from the build outputs.

Produces `release/`:

  * Toolbag5_汉化补丁.exe       — the standard installer (embeds the three payload files)
  * Toolbag5_汉化补丁_绿色版.zip — portable package: batch scripts, PowerShell helper,
                                   and the compiled payload under payload/
  * 使用说明.txt                — end-user instructions

Everything here is generated; run tools/build_release.py first.
"""
from __future__ import annotations

import shutil
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DIST = ROOT / "dist"
GREEN = ROOT / "green"
OUT = ROOT / "release"

INSTALLER = "Toolbag5_汉化补丁.exe"
ZIP_NAME = "Toolbag5_汉化补丁_绿色版.zip"
ZIP_ROOT = "Toolbag5_汉化补丁_绿色版"

# Launcher scripts and the PowerShell helper come from the repo; the compiled
# payload comes from dist/ (produced by the native build + patch data).
REPO_FILES = [
    "安装.bat",
    "卸载.bat",
    "查看状态.bat",
    "创建快捷方式.bat",
    "使用说明.txt",
    "tools/patch.ps1",
]
PAYLOAD_FILES = [
    "Toolbag5ChineseLauncher.exe",
    "Toolbag5ChineseRuntime.dll",
    "Toolbag5Chinese.dat",
]


def build_zip() -> Path:
    out = OUT / ZIP_NAME
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for rel in REPO_FILES:
            src = GREEN / rel
            if not src.exists():
                raise SystemExit(f"missing for zip: {src}")
            z.write(src, f"{ZIP_ROOT}/{rel}")
        for name in PAYLOAD_FILES:
            src = DIST / name
            if not src.exists():
                raise SystemExit(f"missing for zip: {src}\nrun tools/build_release.py first")
            z.write(src, f"{ZIP_ROOT}/payload/{name}")
    return out


def main() -> None:
    # The Windows console is often GBK; avoid crashing while printing the Chinese names.
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

    if OUT.exists():
        shutil.rmtree(OUT)
    OUT.mkdir(parents=True)

    installer = DIST / INSTALLER
    if not installer.exists():
        raise SystemExit(f"missing installer: {installer}\nrun tools/build_release.py first")
    shutil.copy2(installer, OUT / INSTALLER)

    build_zip()
    shutil.copy2(GREEN / "使用说明.txt", OUT / "使用说明.txt")

    for p in sorted(OUT.iterdir()):
        print(f"  {p.name:44} {p.stat().st_size:>12,} bytes")


if __name__ == "__main__":
    main()
