#!/usr/bin/env python3
"""Hybrid Engine 4.0 SCons Build Profiles with sccache auto-detection and 15.9 GB RAM protection.

Usage as standalone CLI helper:
    python misc/hybrid/scons_profiles.py --profile hybrid_dev --print
    python misc/hybrid/scons_profiles.py --profile hybrid_release --run

Usage from custom.py in the Godot source root:
    from misc.hybrid.scons_profiles import apply_profile
    locals().update(apply_profile("hybrid_dev"))
"""

import argparse
import os
import shutil
import subprocess
import sys

# Default safety ceiling for 15.9 GB RAM / 10C-20T Xeon E5-2630 v4 hosts.
SAFE_RAM_LIMIT_GB = 16.0
SAFE_DEFAULT_JOBS = 10
SAFE_SCU_LIMIT = 32

PROFILES = {
    "hybrid_dev": {
        "platform": "windows",
        "target": "editor",
        "arch": "x86_64",
        "angle": "no",
        "scu_build": "yes",
        "scu_limit": str(SAFE_SCU_LIMIT),
        "debug_symbols": "yes",
        "optimize": "speed",
        "tracy": "no",
    },
    "hybrid_release": {
        "platform": "windows",
        "target": "template_release",
        "arch": "x86_64",
        "angle": "no",
        "scu_build": "yes",
        "scu_limit": str(SAFE_SCU_LIMIT),
        "debug_symbols": "no",
        "optimize": "speed",
        "lto": "auto",
        "tracy": "no",
    },
    "hybrid_double": {
        "platform": "windows",
        "target": "editor",
        "arch": "x86_64",
        "angle": "no",
        "scu_build": "yes",
        "scu_limit": str(SAFE_SCU_LIMIT),
        "precision": "double",
        "debug_symbols": "yes",
        "tracy": "no",
    },
}


def detect_total_ram_gb() -> float:
    """Return total physical RAM in GiB (best-effort cross-platform)."""
    if sys.platform == "win32":
        try:
            import ctypes

            class MEMORYSTATUSEX(ctypes.Structure):
                _fields_ = [
                    ("dwLength", ctypes.c_ulong),
                    ("dwMemoryLoad", ctypes.c_ulong),
                    ("ullTotalPhys", ctypes.c_ulonglong),
                    ("ullAvailPhys", ctypes.c_ulonglong),
                    ("ullTotalPageFile", ctypes.c_ulonglong),
                    ("ullAvailPageFile", ctypes.c_ulonglong),
                    ("ullTotalVirtual", ctypes.c_ulonglong),
                    ("ullAvailVirtual", ctypes.c_ulonglong),
                    ("ullAvailExtendedVirtual", ctypes.c_ulonglong),
                ]

            stat = MEMORYSTATUSEX()
            stat.dwLength = ctypes.sizeof(MEMORYSTATUSEX)
            if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(stat)):
                return stat.ullTotalPhys / (1024.0 ** 3)
        except Exception:
            pass
    try:
        pages = os.sysconf("SC_PHYS_PAGES")
        page_size = os.sysconf("SC_PAGE_SIZE")
        return (pages * page_size) / (1024.0 ** 3)
    except Exception:
        return SAFE_RAM_LIMIT_GB


def detect_sccache() -> str:
    """Return path to sccache binary if available on PATH, else empty string."""
    return shutil.which("sccache") or ""


def recommended_jobs(ram_gb: float = None) -> int:
    """Compute safe -j parallelism honoring the 15.9 GB RAM ceiling."""
    if ram_gb is None:
        ram_gb = detect_total_ram_gb()
    cpus = os.cpu_count() or SAFE_DEFAULT_JOBS
    if ram_gb <= 16.5:
        return min(SAFE_DEFAULT_JOBS, max(2, cpus // 2))
    return min(cpus, max(4, int(ram_gb // 1.5)))


def apply_profile(profile_name: str, enable_sccache: bool = True, enable_tracy: bool = False) -> dict:
    """Return a dict of SCons variables for the named profile."""
    if profile_name not in PROFILES:
        raise ValueError(f"Unknown Hybrid SCons profile '{profile_name}'. Available: {', '.join(PROFILES)}")
    cfg = dict(PROFILES[profile_name])
    ram_gb = detect_total_ram_gb()
    if ram_gb <= 16.5:
        cfg["scu_build"] = "yes"
        cfg["scu_limit"] = str(SAFE_SCU_LIMIT)
    if enable_tracy:
        cfg["tracy"] = "yes"
    if enable_sccache:
        scc = detect_sccache()
        if scc:
            cfg["ccache"] = scc
    return cfg


def build_scons_command(profile_name: str, extra_args=None, enable_sccache: bool = True, enable_tracy: bool = False) -> list:
    """Build a complete scons argument list for the selected profile."""
    cfg = apply_profile(profile_name, enable_sccache=enable_sccache, enable_tracy=enable_tracy)
    jobs = recommended_jobs()
    cmd = ["scons"]
    for k, v in cfg.items():
        if k == "ccache":
            continue
        cmd.append(f"{k}={v}")
    cmd.append(f"-j{jobs}")
    if extra_args:
        cmd.extend(extra_args)
    return cmd


def main() -> int:
    parser = argparse.ArgumentParser(description="Hybrid Engine 4.0 SCons Profile Runner")
    parser.add_argument("--profile", choices=sorted(PROFILES.keys()), default="hybrid_dev")
    parser.add_argument("--tracy", action="store_true", help="Enable Tracy profiler macros (tracy=yes)")
    parser.add_argument("--no-sccache", action="store_true", help="Disable sccache auto-detection")
    parser.add_argument("--print", dest="print_only", action="store_true", help="Print command without executing")
    parser.add_argument("--run", action="store_true", help="Execute the generated scons command")
    parser.add_argument("extra", nargs=argparse.REMAINDER)
    args = parser.parse_args()

    scc = "" if args.no_sccache else detect_sccache()
    ram_gb = detect_total_ram_gb()
    cmd = build_scons_command(args.profile, args.extra, enable_sccache=not args.no_sccache, enable_tracy=args.tracy)

    print(f"[HybridSCons] Profile={args.profile} | RAM={ram_gb:.1f} GB | sccache={'FOUND: ' + scc if scc else 'not found'}")
    print(" ".join(cmd))

    if args.run and not args.print_only:
        env = os.environ.copy()
        if scc:
            env["SCCACHE_DIR"] = env.get("SCCACHE_DIR", os.path.join(os.getcwd(), ".sccache"))
        return subprocess.call(cmd, env=env)
    return 0


if __name__ == "__main__":
    sys.exit(main())
