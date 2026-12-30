#!/usr/bin/env python3
"""T020: CI Audit for precision=double safety across modules/hybrid_* and > 50,000 m stability.

Scans all Hybrid Engine C++ headers/sources for unsafe narrow float patterns on large world
coordinates (origin offsets, floating origin shifts, chunk world coordinates) and validates
that real_t / double precision conventions are respected.
"""

import glob
import os
import re
import sys

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
MODULES_GLOB = os.path.join(REPO_ROOT, "modules", "hybrid_*", "*.[hc]*")

# Flag narrowing float variables that explicitly store large world/origin coordinates.
UNSAFE_PATTERNS = [
    (re.compile(r"\bfloat\s+accum_offset_[xyz]\b"), "Accumulated floating origin offset must be double"),
    (re.compile(r"\bfloat\s+world_origin_[xyz]\b"), "World origin coordinate must be double or real_t"),
    (re.compile(r"\bfloat\s+shift_threshold\b"), "Floating origin shift_threshold should be real_t"),
    (re.compile(r"\bfloat\s+chunk_world_size\b"), "chunk_world_size should be real_t"),
]

REQUIRED_DOUBLE_SYMBOLS = [
    (os.path.join(REPO_ROOT, "modules", "hybrid_world", "hybrid_floating_origin_3d.h"), "double accum_offset_x"),
    (os.path.join(REPO_ROOT, "modules", "hybrid_world", "hybrid_floating_origin_3d.h"), "is_double_precision_build"),
    (os.path.join(REPO_ROOT, "modules", "hybrid_world_studio", "hybrid_world_baker.cpp"), "double origin_x"),
]


def main() -> int:
    files = sorted(glob.glob(MODULES_GLOB))
    violations = []
    for path in files:
        with open(path, "r", encoding="utf-8", errors="ignore") as f:
            for lineno, line in enumerate(f, start=1):
                for rx, msg in UNSAFE_PATTERNS:
                    if rx.search(line):
                        rel = os.path.relpath(path, REPO_ROOT)
                        violations.append(f"{rel}:{lineno}: {msg} -> {line.strip()}")

    for req_path, token in REQUIRED_DOUBLE_SYMBOLS:
        if not os.path.isfile(req_path):
            violations.append(f"Missing required double-precision file: {req_path}")
            continue
        with open(req_path, "r", encoding="utf-8", errors="ignore") as f:
            if token not in f.read():
                rel = os.path.relpath(req_path, REPO_ROOT)
                violations.append(f"{rel}: missing required double-precision token '{token}'")

    print(f"[T020 Double-Precision Audit] Scanned {len(files)} hybrid_* C++ files, violations={len(violations)}")
    for v in violations:
        print(f"  [FAIL] {v}")
    return 0 if not violations else 1


if __name__ == "__main__":
    sys.exit(main())
