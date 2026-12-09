"""Switches absent: mode-1 paths stay on the port14 calls, plus one cached frame flag.

rhi-boot=1 without rhi-token stays off the native boot body. Switch files are
read in the startup capture, not inside the frame loop.
"""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / "android" / "host"


def function(text, signature):
    start = text.index(signature)
    end = text.index("{", start) + 1
    depth = 1
    while depth:
        depth += (text[end] == "{") - (text[end] == "}")
        end += 1
    return text[start:end]


def source_gate():
    thread = (HOST / "d3d9_thread.c").read_text(encoding="utf-8").replace("\r\n", "\n")
    queued = function(thread, "void d3d_rt_frame_queued(void)\n")
    if queued.count("__builtin_expect(rhi_frame_route_check, 0)") != 1:
        raise SystemExit("frame path is not one cached flag")
    if "rhi_token_lookup" in queued or "fopen" in queued or "rhi_route_read_switches" in queued:
        raise SystemExit("frame path does new switch work")
    device = (HOST / "d3d9_device.c").read_text(encoding="utf-8").replace("\r\n", "\n")
    host = function(device, "static void *host_or_null(")
    if "__builtin_expect(!rhi_token_active(), 1)" not in host or "void_com_host(guest)" not in host:
        raise SystemExit("host_or_null lost the absent-switch fast path")
    shader = (HOST / "rhi_shader.inc").read_text(encoding="utf-8").replace("\r\n", "\n")
    dev = function(shader, "static d3d_device *rhi_shader_device(")
    early = dev.split("if (!rhi_shader_token)", 1)
    if len(early) != 2 or "rhi_context_lookup" in early[0]:
        raise SystemExit("shader device looks up before the token flag")
    boot = (HOST / "rhi_boot.inc").read_text(encoding="utf-8").replace("\r\n", "\n")
    native = function(boot, "static int rhi_boot_native_on(")
    if "rhi_boot_file && rhi_boot_token && rhi_mode == 1" not in native:
        raise SystemExit("boot does not fail closed without the token")
    core = (HOST / "core.c").read_text(encoding="utf-8").replace("\r\n", "\n")
    resolve = function(core, "recomp_func_t void_resolve(uint32_t va)\n")
    if "rhi_" in resolve or "fopen" in resolve:
        raise SystemExit("void_resolve is no longer the port14 fast path")


def build_and_run():
    resource = (HOST / "d3d9_resource.c").read_text(encoding="utf-8").replace("\r\n", "\n")
    device = (HOST / "d3d9_device.c").read_text(encoding="utf-8").replace("\r\n", "\n")
    thread = (HOST / "d3d9_thread.c").read_text(encoding="utf-8").replace("\r\n", "\n")
    shader = (HOST / "rhi_shader.inc").read_text(encoding="utf-8").replace("\r\n", "\n")
    boot = (HOST / "rhi_boot.inc").read_text(encoding="utf-8").replace("\r\n", "\n")
    token = function(resource, "static int rhi_token_mode_file(") + "\n" + function(resource, "int rhi_token_active(")
    host = function(device, "static void *host_or_null(")
    queued = function(thread, "void d3d_rt_frame_queued(void)\n")
    shader_dev = function(shader, "static d3d_device *rhi_shader_device(")
    boot_fns = (function(boot, "static int rhi_boot_switch(") + "\n"
                + function(boot, "void rhi_boot_capture(") + "\n"
                + function(boot, "static int rhi_boot_native_on("))
    source = r"""#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "native_mode.inc"
static const char *data_dir;
const char *void_data_dir(void) { return data_dir; }
static int opens, hosts, guest_calls, routes, ticks;
FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode) { ++opens; return __real_fopen(path, mode); }
void *void_com_host(uint32_t guest) { (void)guest; ++hosts; return (void *)(uintptr_t)1; }
void *rhi_guest_object(uint32_t guest) { (void)guest; ++guest_calls; return (void *)(uintptr_t)2; }
static int rhi_token_ready, rhi_token_on;
""" + token + "\n" + host + r"""
static int render_wakeup_stats;
static int wake_frames;
static void wake_log(void) {}
#define memory_order_relaxed 0
#define atomic_fetch_add_explicit(p, n, o) (*(p) += (n))
#define atomic_fetch_add(p, n) (*(p) += (n))
int rhi_frame_route_check;
int rhi_trace_enabled;
static void rhi_trace_event(const char *a, const char *b, const char *c, uint64_t n)
{ (void)a; (void)b; (void)c; (void)n; }
static void rhi_trace_tick(void) { ++ticks; }
static void rhi_route_on_frame(void) { ++routes; }
static int threaded;
static int frames_queued;
""" + queued + r"""
typedef struct { struct { uint32_t guest; } com; } d3d_device;
static d3d_device shader_dev;
d3d_device *g_d3d_device = &shader_dev;
static uint32_t words[8];
#define MEM32(a) words[(uint32_t)(a) >> 2]
static int rhi_shader_token;
static int rhi_shader_current_mode(void) { return 1; }
typedef struct RhiContext RhiContext;
static void *rhi_shader_context_legacy(const RhiContext *c) { (void)c; abort(); return NULL; }
RhiContext *rhi_context_lookup(uint32_t rhi) { (void)rhi; abort(); return NULL; }
void *rhi_context_accept(uint32_t a, uint32_t b, uint32_t c, void *d, int m)
{ (void)a; (void)b; (void)c; (void)d; (void)m; abort(); return NULL; }
""" + shader_dev + r"""
static int rhi_boot_file, rhi_boot_token, rhi_boot_captured;
static int rhi_mode;
""" + boot_fns + r"""
int main(int argc, char **argv) {
    assert(argc == 2);
    data_dir = argv[1];
    int startup = opens;
    assert(rhi_token_active() == 0);
    int after = opens;
    assert(after > startup);
    for (int i = 0; i < 1000; ++i) {
        assert(host_or_null(0x1000) == (void *)(uintptr_t)1);
        d3d_rt_frame_queued();
        assert(rhi_boot_native_on() == 0);
    }
    assert(opens == after && hosts == 1000 && guest_calls == 0 && routes == 0 && ticks == 0);
    rhi_mode = 1;
    rhi_boot_capture();
    int booted = opens;
    assert(rhi_boot_native_on() == 0);
    for (int i = 0; i < 1000; ++i) assert(rhi_boot_native_on() == 0);
    assert(opens == booted);
    shader_dev.com.guest = 7;
    words[3] = 7;
    assert(rhi_shader_device(0) == &shader_dev);
    rhi_frame_route_check = 1;
    d3d_rt_frame_queued();
    assert(routes == 1 && ticks == 0 && guest_calls == 0);
    rhi_trace_enabled = 1;
    d3d_rt_frame_queued();
    assert(ticks == 1 && routes == 1);
    return 0;
}
"""
    cc = os.environ.get("CC", "cc")
    with tempfile.TemporaryDirectory(prefix="ut3-msl1-gate-") as temp:
        root = Path(temp)
        data = root / "userdata"
        data.mkdir()
        (data / "rhi-boot").write_bytes(b"1")
        src = root / "gate.c"
        exe = root / "gate"
        src.write_text(source, encoding="utf-8", newline="\n")
        built = subprocess.run([cc, "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror",
                                "-Wno-unused-function", "-I" + str(HOST),
                                "-Wl,--wrap=fopen", str(src), "-o", str(exe)],
                               capture_output=True, text=True)
        if built.returncode:
            raise SystemExit(built.stderr)
        ran = subprocess.run([str(exe), str(data)], capture_output=True, text=True, timeout=30)
        if ran.returncode:
            raise SystemExit(ran.stderr or ran.stdout or f"gate rc {ran.returncode}")
    print("msl1 gate PASS")


if __name__ == "__main__":
    source_gate()
    build_and_run()
