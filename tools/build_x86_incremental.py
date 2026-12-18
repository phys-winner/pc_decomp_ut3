"""Header fingerprint used by the lift32 math test.

UT3 has no Windows x86 recompile stage. This module is only the two functions
the math replay test calls. It does not compile native objects.
"""
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def fingerprint(source_hash, headers, compiler, options):
    value = dict(source_sha256=source_hash, headers=headers, compiler=compiler, options=options)
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def project_headers(names):
    paths = [ROOT / "android/runtime/instruction_math.h"]
    for directory in ("reference/pcrecomp/runtime/recomp32", "reference/pcrecomp/runtime/native32"):
        paths += sorted((ROOT / directory).glob("*.h"))
    for name in names:
        paths += sorted((ROOT / f"generated/{name}-x86").glob("*.h"))
    return paths
