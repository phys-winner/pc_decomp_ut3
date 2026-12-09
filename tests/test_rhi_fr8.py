"""Six behavioral FR8 regressions; FR8_VERIFY_BEFORE=1 also proves old failures."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / "android/host"


def queue_test(frozen=False):
    thread = (HOST / "d3d9_thread.c").read_text()
    globals_ = thread[thread.index("#define RING_BYTES"):thread.index("static int state_check;")]
    publish = thread[thread.index("static void publish(void)"):thread.index("/* The game's thread waits")]
    records = thread[thread.index("void *d3d_rt_begin("):thread.index("void d3d_rt_flush(")]
    if frozen:
        # d3d9_thread.c was outside snap-RH8. Reconstruct its unchanged old
        # behavior by removing precisely the new heap accounting and publish gate.
        lo = records.index("    if (size > BIG_BYTES || heap_written != heap_seen) {")
        hi = records.index("    if (size > BIG_BYTES) {", lo)
        records = records[:lo] + records[hi:]
        records = records.replace("|| open_heap_bytes ||", "||")
    source = (ROOT / "tests/test_rhi_fr8_queue.c").read_text()
    source = source.replace("/* GLOBALS */", globals_).replace("/* PUBLISH */", publish).replace("/* RECORDS */", records)
    with tempfile.TemporaryDirectory(prefix="ut3-fr8-spill-") as temp:
        path, binary = Path(temp) / "test.c", Path(temp) / "test"
        path.write_text(source)
        flags = ["cc", "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-variable"]
        if os.environ.get("RH8_SANITIZE"):
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        compiled = subprocess.run([*flags, str(path), "-o", str(binary)], capture_output=True, text=True)
        if compiled.returncode:
            raise RuntimeError(compiled.stderr)
        return subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)


cases = [(1, "up"), (2, "up"), (3, "gles_draw"), (3, "vk_direct"), (4, "vk_direct"), (5, "up"), (6, None)]
for finding, fixture in cases:
    for before in ((True, False) if os.environ.get("FR8_VERIFY_BEFORE") else (False,)):
        if fixture:
            env = dict(os.environ, FR8_CASE=str(finding))
            if before:
                env["FR8_FROZEN"] = "1"
            else:
                env.pop("FR8_FROZEN", None)
            result = subprocess.run([sys.executable, "-B", f"tests/test_rhi_{fixture}.py"], cwd=ROOT,
                                    env=env, capture_output=True, text=True, timeout=120)
        else:
            result = queue_test(before)
        if before:
            assert result.returncode and ("Assertion" in result.stdout + result.stderr or "assertion" in result.stdout + result.stderr or "SIGABRT" in result.stderr), result.stderr
            print(f"FR8.{finding} {fixture or 'queue'}: old behavior fails its regression", flush=True)
        else:
            if result.returncode:
                print(result.stdout + result.stderr)
            assert result.returncode == 0, (finding, fixture, result.returncode)
            print(f"FR8.{finding} {fixture or 'queue'}: PASS", flush=True)
