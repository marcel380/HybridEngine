#!/usr/bin/env python3
"""Package a compiled Hybrid Engine Windows x64 build into verified GitHub Release artifacts.

Produces:
  - HybridEngine-<VERSION>-windows-x86_64.zip
  - SHA256SUMS.txt
  - hybrid_release.json
  - RELEASE_NOTES.md
"""

import argparse
import datetime
import hashlib
import json
import re
import sys
import zipfile
from pathlib import Path

SEMVER_RE = re.compile(r"^v?(\d+\.\d+\.\d+)(?:-([0-9A-Za-z.-]+))?$")
REQUIRED_EXECUTABLES = ["godot.windows.editor.x86_64.exe"]
PACKAGED_EXECUTABLE = "HybridEngine.exe"
OPTIONAL_FILES = [
    ("godot.windows.editor.x86_64.console.exe", "HybridEngine.console.exe"),
    ("D3D12Core.dll", "D3D12Core.dll"),
    ("d3d12SDKLayers.dll", "d3d12SDKLayers.dll"),
]


def parse_version_and_channel(raw_version: str, channel_override: str = "") -> tuple[str, str, str]:
    match = SEMVER_RE.match(raw_version.strip())
    if not match:
        raise ValueError(f"Invalid semantic version '{raw_version}'. Expected e.g. 0.1.0, 0.2.0-preview.1, 0.2.0-dev.1")

    core = match.group(1)
    prerelease = match.group(2) or ""
    version = f"{core}-{prerelease}" if prerelease else core
    tag = f"v{version}"

    if channel_override:
        channel = channel_override.strip().capitalize()
        if channel not in ("Stable", "Beta", "Preview", "Dev"):
            raise ValueError(f"Invalid channel '{channel_override}'. Use Stable, Beta, Preview, or Dev.")
    else:
        lower_pre = prerelease.lower()
        if not lower_pre:
            channel = "Stable"
        elif "beta" in lower_pre:
            channel = "Beta"
        elif any(tok in lower_pre for tok in ("dev", "alpha", "nightly")):
            channel = "Dev"
        else:
            channel = "Preview"

    return version, tag, channel


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            chunk = f.read(1024 * 1024)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest().lower()


def verify_zip_safe(zip_path: Path, expected_exe: str) -> None:
    with zipfile.ZipFile(zip_path, "r") as zf:
        bad = zf.testzip()
        if bad is not None:
            raise RuntimeError(f"Corrupted ZIP entry detected: {bad}")
        names = zf.namelist()
        if not names:
            raise RuntimeError("Generated ZIP archive is empty.")
        found_exe = False
        for name in names:
            norm = name.replace("\\", "/")
            if norm.startswith("/") or ":" in norm or ".." in norm.split("/"):
                raise RuntimeError(f"Unsafe ZIP path detected: {name}")
            if norm == expected_exe or norm.endswith("/" + expected_exe):
                found_exe = True
        if not found_exe:
            raise RuntimeError(f"Required executable '{expected_exe}' missing from ZIP.")


def package_release(
    bin_dir: Path,
    out_dir: Path,
    raw_version: str,
    channel_override: str = "",
    godot_base: str = "4.8-stable",
    license_file: Path | None = None,
) -> dict:
    version, tag, channel = parse_version_and_channel(raw_version, channel_override)
    out_dir.mkdir(parents=True, exist_ok=True)

    exe_path = bin_dir / REQUIRED_EXECUTABLES[0]
    if not exe_path.is_file():
        raise FileNotFoundError(f"Editor executable not found: {exe_path}")

    zip_name = f"HybridEngine-{version}-windows-x86_64.zip"
    zip_path = out_dir / zip_name
    tmp_zip = out_dir / f".{zip_name}.tmp"
    if tmp_zip.exists():
        tmp_zip.unlink()

    published_date = datetime.date.today().isoformat()
    version_txt = (
        f"Hybrid Engine {version}\n"
        f"Channel: {channel}\n"
        f"Platform: windows-x86_64\n"
        f"Godot Base: {godot_base}\n"
        f"Built: {published_date}\n"
    )

    files_included = []
    with zipfile.ZipFile(tmp_zip, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
        zf.write(exe_path, arcname=PACKAGED_EXECUTABLE)
        files_included.append(PACKAGED_EXECUTABLE)

        for src_name, dst_name in OPTIONAL_FILES:
            p = bin_dir / src_name
            if p.is_file():
                zf.write(p, arcname=dst_name)
                files_included.append(dst_name)

        if license_file and license_file.is_file():
            zf.write(license_file, arcname="LICENSE.txt")
            files_included.append("LICENSE.txt")

        zf.writestr("VERSION.txt", version_txt)
        files_included.append("VERSION.txt")

    verify_zip_safe(tmp_zip, PACKAGED_EXECUTABLE)
    if zip_path.exists():
        zip_path.unlink()
    tmp_zip.rename(zip_path)

    digest = sha256_file(zip_path)
    size_bytes = zip_path.stat().st_size

    # 1. SHA256SUMS.txt
    sums_path = out_dir / "SHA256SUMS.txt"
    sums_path.write_text(f"{digest}  {zip_name}\n", encoding="utf-8", newline="\n")

    # 2. hybrid_release.json (schema v2 supports optional delta_patches #102 & brand name Hybridengine X.Y.Z)
    brand_name = f"Hybridengine {version}" + (f" ({channel})" if channel != "Stable" else "")
    manifest = {
        "schema_version": 2,
        "name": brand_name,
        "version": version,
        "tag": tag,
        "channel": channel,
        "platform": "Windows x64",
        "platform_id": "windows-x86_64",
        "godot_base": godot_base,
        "published_at": published_date,
        "asset_name": zip_name,
        "size_bytes": size_bytes,
        "sha256": digest,
        "executable": PACKAGED_EXECUTABLE,
        "included_files": files_included,
        "delta_patches": [],
        "requirements": "Windows 10/11 x64 • Vulkan 1.2 / Direct3D 12 / OpenGL 3.3 • ~450 MB free disk space",
    }
    manifest_path = out_dir / "hybrid_release.json"
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8", newline="\n")

    # 3. RELEASE_NOTES.md
    notes = (
        f"# Hybrid Engine {version} ({channel})\n\n"
        f"- **Version:** `{version}` (`{tag}`)\n"
        f"- **Channel:** `{channel}`\n"
        f"- **Base Engine:** Godot `{godot_base}`\n"
        f"- **Platform:** Windows x64 (`windows-x86_64`)\n"
        f"- **Release Date:** `{published_date}`\n\n"
        f"## Requirements\n\n"
        f"{manifest['requirements']}\n\n"
        f"## Verification\n\n"
        f"- Package: `{zip_name}` ({size_bytes / (1024 * 1024):.2f} MB)\n"
        f"- SHA-256: `{digest}`\n\n"
        f"Install directly from **Hybrid Hub → Installs → Available**.\n"
    )
    notes_path = out_dir / "RELEASE_NOTES.md"
    notes_path.write_text(notes, encoding="utf-8", newline="\n")

    return manifest


def main() -> int:
    parser = argparse.ArgumentParser(description="Package Hybrid Engine Windows x64 release artifacts.")
    parser.add_argument("--bin-dir", required=True, help="Directory containing compiled godot.windows.editor.x86_64.exe")
    parser.add_argument("--out-dir", required=True, help="Output directory for release artifacts")
    parser.add_argument("--version", required=True, help="Semantic version or tag (e.g. 0.1.0, v0.2.0-preview.1)")
    parser.add_argument("--channel", default="", help="Optional override: Stable, Preview, or Dev")
    parser.add_argument("--godot-base", default="4.8-stable", help="Upstream Godot base version")
    parser.add_argument("--license-file", default="", help="Optional path to LICENSE.txt")
    args = parser.parse_args()

    license_path = Path(args.license_file) if args.license_file else None
    manifest = package_release(
        bin_dir=Path(args.bin_dir),
        out_dir=Path(args.out_dir),
        raw_version=args.version,
        channel_override=args.channel,
        godot_base=args.godot_base,
        license_file=license_path,
    )
    print(json.dumps(manifest, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
