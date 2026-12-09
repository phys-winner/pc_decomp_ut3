"""Exercise the production render queue/wait code on a Linux/WSL host."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
thread = (ROOT / "android/host/d3d9_thread.c").read_text()
api = (ROOT / "android/host/d3d9_thread.inc").read_text()
api = api[api.index("typedef void (*d3d_rt_fn)"):api.index("/* ------------------------------------------------------------- the mirror")]
queue = thread[thread.index("#define RING_BYTES"):thread.index("/* ------------------------------------------------------------- the mirror")]
# Affinity, tracing and identity registries are outside the wait/queue under test.
lo, hi = queue.index("/* Cores for the render thread."), queue.index("static _Atomic int render_tid;")
queue = queue[:lo] + "static void leave_game_cores(void) {}\n" + queue[hi:]
lo, hi = queue.index("static void run_shadow_retire"), queue.index("uint64_t d3d_rt_position")
queue = queue[:lo] + queue[hi:]
fixture = (ROOT / "tests/test_render_wakeups.c").read_text()
fixture = fixture.replace("/* PRODUCTION_API */", api).replace("/* PRODUCTION_QUEUE */", queue)
resource = (ROOT / "android/host/d3d9_resource.c").read_text()
publication = resource[resource.index("static void query_publish"):resource.index("/* Keeps a finished result")]
pending = resource[resource.index("static _Thread_local unsigned query_pending_spins;"):resource.index("void d3d_rhi_log")]
fixture = fixture.replace("/* PRODUCTION_QUERY_PUBLICATION */", publication + pending)
with tempfile.TemporaryDirectory(prefix="ut3-render-wakeups-") as temp:
    source, binary = Path(temp) / "test.c", Path(temp) / "test"
    source.write_text(fixture)
    flags = ["cc", "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror", "-pthread"]
    sanitize = os.environ.get("RENDER_WAKE_SANITIZE")
    if sanitize:
        assert sanitize in ("address,undefined", "thread")
        flags += ["-fsanitize=" + sanitize, "-fno-omit-frame-pointer", "-fno-pie", "-no-pie"]
    subprocess.run([*flags, str(source), "-o", str(binary)], check=True)
    settings = Path(temp) / "userdata"
    settings.mkdir()
    (settings / "render-wakeup-stats").write_text("1\n")
    env = dict(os.environ, WAKE_TEST_DIR=str(settings))
    for mode in (0, 1, 2):
        (settings / "render-wakeup").write_text(str(mode) + "\n")
        subprocess.run([str(binary), str(mode)], env=env, check=True, timeout=120)
    # Missing/invalid settings retain the startup default; stats remain opt-in.
    for setting in (None, "7", "invalid"):
        path = settings / "render-wakeup"
        if setting is None:
            path.unlink()
        else:
            path.write_text(setting)
        (settings / "render-wakeup-stats").write_text("0\n")
        subprocess.run([str(binary), "2", "startup"], env=env, check=True, timeout=10)
