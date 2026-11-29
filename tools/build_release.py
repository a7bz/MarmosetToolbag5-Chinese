"""Build the release artifacts from committed data and source.

The published package needs neither the installed game nor Marmoset's executable:

    1. compile the native launcher / runtime DLL from source/  (MSVC x64)
    2. pack the translation data into Toolbag5Chinese.dat      (TBZ2 container)
    3. embed those three files into the C# installer
    4. assemble release/ (installer, portable zip, readme)

Usage:
    python tools/build_release.py

Requirements:
    * Visual Studio 2022+ with the "Desktop development with C++" workload
    * .NET Framework 4.8 reference assemblies and Roslyn csc
"""
from __future__ import annotations

import base64
import json
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DIST = ROOT / "dist"
NATIVE_OUT = ROOT / "build" / "out"
PATCH_JSON = DIST / "patch.json"
TEXT = DIST / "english.txt"

MAGIC = b"TBZ2"

LAUNCHER = "Toolbag5ChineseLauncher.exe"
RUNTIME_DLL = "Toolbag5ChineseRuntime.dll"
DATA_FILE = "Toolbag5Chinese.dat"

INSTALLER = "Toolbag5_汉化补丁.exe"


def load_patch() -> dict:
    if not PATCH_JSON.exists():
        raise SystemExit(
            f"missing {PATCH_JSON}\n"
            "This file holds the compiled translation and is committed on purpose."
        )
    if not TEXT.exists():
        raise SystemExit(f"missing {TEXT}\nrun tools/build_text.py first")
    return json.loads(PATCH_JSON.read_text(encoding="utf-8"))


def build_payload(patch: dict) -> bytes:
    """Serialise the patch set into the TBZ2 container the runtime parses."""
    text = TEXT.read_bytes()
    orig_exe_sha = bytes.fromhex(patch["exe_sha256_orig"])
    orig_text_sha = bytes.fromhex(patch["text_sha256_orig"])

    out = bytearray()
    out += MAGIC
    out += struct.pack("<i", len(patch["patches"]))
    for off, old_b64, new_b64 in patch["patches"]:
        old = base64.b64decode(old_b64)
        new = base64.b64decode(new_b64)
        out += struct.pack("<i", int(off))
        out += struct.pack("<i", len(old)) + old
        out += struct.pack("<i", len(new)) + new

    out += struct.pack("<i", len(text)) + text
    ver = patch["app_version"].encode("utf-8")
    out += struct.pack("<i", len(ver)) + ver
    out += struct.pack("<i", int(patch["exe_size"]))
    out += struct.pack("<i", 32) + orig_exe_sha
    out += struct.pack("<i", 32) + orig_text_sha

    # v2 trailer: length immediates that must be widened with the strings
    edits = patch.get("len_edits") or []
    out += struct.pack("<i", len(edits))
    for imm, old_v, new_v in edits:
        out += struct.pack("<iii", int(imm), int(old_v), int(new_v))

    return bytes(out)


def verify_payload(blob: bytes, patch: dict) -> None:
    """Round-trip the payload so a malformed build can never be published."""
    assert blob[:4] == MAGIC
    pos = 4
    n = struct.unpack_from("<i", blob, pos)[0]
    pos += 4
    assert n == len(patch["patches"]), "patch count mismatch"

    for i in range(n):
        off = struct.unpack_from("<i", blob, pos)[0]
        pos += 4
        ol = struct.unpack_from("<i", blob, pos)[0]
        pos += 4
        old = blob[pos:pos + ol]
        pos += ol
        nl = struct.unpack_from("<i", blob, pos)[0]
        pos += 4
        new = blob[pos:pos + nl]
        pos += nl
        assert off == int(patch["patches"][i][0]), f"patch {i} offset"
        assert old == base64.b64decode(patch["patches"][i][1]), f"patch {i} old"
        assert new == base64.b64decode(patch["patches"][i][2]), f"patch {i} new"

    tl = struct.unpack_from("<i", blob, pos)[0]
    pos += 4
    assert blob[pos:pos + tl] == TEXT.read_bytes(), "text mismatch"
    pos += tl
    vl = struct.unpack_from("<i", blob, pos)[0]
    pos += 4
    assert blob[pos:pos + vl].decode("utf-8") == patch["app_version"], "version mismatch"
    pos += vl
    pos += 4                                     # original exe size
    pos += 4 + 32                                # exe sha256
    pos += 4 + 32                                # text sha256
    n_imm = struct.unpack_from("<i", blob, pos)[0]
    pos += 4
    assert n_imm == len(patch.get("len_edits") or []), "length-immediate count mismatch"
    pos += n_imm * 12
    assert pos == len(blob), f"trailing bytes: {len(blob) - pos}"


# --------------------------------------------------------------- native build

def build_native() -> None:
    """Compile source/ with MSVC; the script finds vcvars64.bat itself."""
    bat = ROOT / "source" / "build.bat"
    if not bat.exists():
        raise SystemExit(f"missing {bat}")
    print("building native launcher and runtime …")
    r = subprocess.run(["cmd", "/c", str(bat)], cwd=str(ROOT))
    if r.returncode != 0:
        raise SystemExit("native build failed")

    for name in (LAUNCHER, RUNTIME_DLL):
        p = NATIVE_OUT / name
        if not p.exists():
            raise SystemExit(f"native build did not produce {p}")
        print(f"  {name:32} {p.stat().st_size:>10,} bytes")


# --------------------------------------------------------------- installer

def _vswhere_csc() -> list[Path]:
    """Ask Visual Studio where its Roslyn compiler is. Covers every VS version/edition."""
    vswhere = Path(r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe")
    if not vswhere.exists():
        return []
    found: list[Path] = []
    for extra in (["-requires", "Microsoft.VisualStudio.Component.Roslyn.Compiler"], []):
        try:
            r = subprocess.run(
                [str(vswhere), "-latest", "-products", "*", *extra,
                 "-find", r"MSBuild\**\Bin\Roslyn\csc.exe"],
                capture_output=True, text=True, timeout=60,
            )
        except Exception:
            continue
        for line in r.stdout.splitlines():
            p = Path(line.strip())
            if p.is_file() and p not in found:
                found.append(p)
    return found


def find_csc() -> Path:
    # An explicit override keeps odd machine layouts workable.
    env = os.environ.get("CSC_PATH")
    if env:
        p = Path(env)
        if p.is_file():
            return p
        raise SystemExit(f"CSC_PATH is set but not a file: {p}")

    candidates = _vswhere_csc()
    # Fall back to well-known layouts in case vswhere is missing or the workload differs.
    for base in (Path(r"C:\Program Files\Microsoft Visual Studio"),
                 Path(r"C:\Program Files (x86)\Microsoft Visual Studio")):
        if base.is_dir():
            candidates += sorted(base.glob(r"*\*\MSBuild\*\Bin\Roslyn\csc.exe"))
    for c in candidates:
        if c.is_file():
            return c

    legacy = Path(r"C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe")
    if legacy.is_file():
        print("warning: no Roslyn csc found, falling back to the in-box C# 5 compiler")
        return legacy
    raise SystemExit(
        "no C# compiler found; install Visual Studio Build Tools (Roslyn csc is required)"
    )


def find_reference_assemblies() -> Path | None:
    """Locate the .NET Framework reference assemblies; None means use the runtime ones."""
    roots = [
        Path(r"C:\Program Files (x86)\Reference Assemblies\Microsoft\Framework\.NETFramework"),
        Path(r"C:\Program Files\Reference Assemblies\Microsoft\Framework\.NETFramework"),
    ]
    for base in (Path(r"C:\Program Files\Microsoft Visual Studio"),
                 Path(r"C:\Program Files (x86)\Microsoft Visual Studio")):
        if base.is_dir():
            roots += sorted(base.glob(r"*\*\Reference Assemblies\Microsoft\Framework\.NETFramework"))

    found: list[Path] = []
    for root in roots:
        if not root.is_dir():
            continue
        for p in root.glob("v4.*"):
            if p.name in ("v4.0", "v4.5", "v4.5.1", "v4.5.2", "v4.6", "v4.6.1", "v4.X"):
                continue
            if (p / "System.dll").is_file():
                found.append(p)
    if found:
        found.sort(key=lambda p: [int(x) for x in p.name.lstrip("v").split(".")])
        return found[-1]
    print("warning: no .NET Framework reference assemblies found, using the runtime assemblies")
    return None


def framework_dir() -> Path:
    for p in (Path(r"C:\Windows\Microsoft.NET\Framework64\v4.0.30319"),
              Path(r"C:\Windows\Microsoft.NET\Framework\v4.0.30319")):
        if p.is_dir():
            return p
    raise SystemExit("no .NET Framework runtime found")


def compile_installer() -> Path:
    csc = find_csc()
    ref = find_reference_assemblies() or framework_dir()
    roslyn = "roslyn" in str(csc).lower()

    exe_out = DIST / INSTALLER
    cmd = [
        str(csc), "/nologo", "/target:winexe", "/platform:anycpu", "/optimize+",
        "/win32manifest:" + str(ROOT / "installer" / "app.manifest"),
        "/win32icon:" + str(ROOT / "installer" / "app.ico"),
        f"/r:{ref / 'System.dll'}",
        f"/r:{ref / 'System.Core.dll'}",
        f"/r:{ref / 'System.Drawing.dll'}",
        f"/r:{ref / 'System.Windows.Forms.dll'}",
        f"/resource:{DIST / LAUNCHER},{LAUNCHER}",
        f"/resource:{DIST / RUNTIME_DLL},{RUNTIME_DLL}",
        f"/resource:{DIST / DATA_FILE},{DATA_FILE}",
        "/out:" + str(exe_out),
        str(ROOT / "installer" / "Setup.cs"),
    ]
    if roslyn:
        cmd.insert(5, "/langversion:7.3")
    print(f"compiling installer with {csc} …")
    r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
    if r.returncode != 0:
        print(r.stdout or "")
        print(r.stderr or "")
        raise SystemExit("compile failed")
    print(f"wrote {exe_out.name}  {exe_out.stat().st_size} bytes")
    return exe_out


# --------------------------------------------------------------- main

def stage_binaries(blob: bytes) -> None:
    for name in (LAUNCHER, RUNTIME_DLL):
        shutil.copy2(NATIVE_OUT / name, DIST / name)
    (DIST / DATA_FILE).write_bytes(blob)


def main() -> None:
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

    patch = load_patch()
    print(f"patches: {len(patch['patches'])}  len_edits: {len(patch.get('len_edits') or [])}")

    blob = build_payload(patch)
    verify_payload(blob, patch)
    print(f"payload: {len(blob)} bytes  round-trip OK")

    build_native()
    stage_binaries(blob)
    print(f"wrote {DATA_FILE}  {len(blob)} bytes")

    compile_installer()

    r = subprocess.run([sys.executable, str(ROOT / "tools" / "package.py")],
                       capture_output=True, text=True, encoding="utf-8", errors="replace")
    print(r.stdout or "")
    if r.returncode != 0:
        print(r.stderr or "")
        raise SystemExit("packaging failed")

    print("release artifacts ready")


if __name__ == "__main__":
    main()
