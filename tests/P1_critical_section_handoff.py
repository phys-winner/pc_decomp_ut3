"""Run the actual CS functions with a deterministic scheduler on Windows.

NDK clang builds a freestanding native test DLL; no Android device, SDK linker
libraries, full project build, or third-party Python packages are needed.
"""
import ctypes
import os
from pathlib import Path
import subprocess


ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build/relay-20261202/P1-obj"
CLANG = (Path(os.environ["LOCALAPPDATA"]) /
         "Android/Sdk/ndk/27.2.12479018/toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe")
source = (ROOT / "android/host/threads.c").read_text(encoding="utf-8")
declarations = source[source.index("static pthread_mutex_t cs_lock"):
                      source.index("static uint32_t cs_effective_spin")]
functions = source[source.index("static void cs_enter(uint32_t cs)"):
                   source.index("WINAPI_EXPORT(K32, EnterCriticalSection")]
try_enter = source[source.index("WINAPI_EXPORT(K32, TryEnterCriticalSection"):
                   source.index("/* Interlocked operations")]
prefix = r"""
typedef unsigned int uint32_t;
typedef int pthread_mutex_t;
typedef struct { int signals; } pthread_cond_t;
#define PTHREAD_MUTEX_INITIALIZER 0
#define PTHREAD_COND_INITIALIZER {0}
#define NULL ((void *)0)
static uint32_t memory[64], tid, args[1], g_cur_func;
static int waits, signals, destroys, logs, mode;
#define MEM32(address) memory[(address) / 4]
#define ARG(index) args[index]
#define WINAPI_EXPORT(module, name, count) static uint32_t name(void)
static uint32_t void_thread_id(void) { return tid; }
static void void_log(const char *fmt, ...) { ++logs; }
static int pthread_mutex_lock(pthread_mutex_t *lock) { return 0; }
static int pthread_mutex_unlock(pthread_mutex_t *lock) { return 0; }
static int pthread_cond_signal(pthread_cond_t *cond) { ++cond->signals; ++signals; return 0; }
static int pthread_cond_destroy(pthread_cond_t *cond) { ++destroys; return 0; }
static void cs_leave(uint32_t cs);
static void release_as_owner(void) {
    uint32_t saved = tid;
    tid = MEM32(12);
    cs_leave(0);
    tid = saved;
}
static void void_blocking_begin(void) { if (mode == 1) release_as_owner(); }
static void void_blocking_end(void) {}
static int pthread_cond_wait(pthread_cond_t *cond, pthread_mutex_t *lock) {
    ++waits;
    if (waits == 2) release_as_owner(); /* first return is spurious */
    return 0;
}
"""
tests = r"""
#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)
static void reset(void) {
    for (int i = 0; i < 64; ++i) memory[i] = 0;
    tid = 1; waits = signals = destroys = logs = mode = 0;
    cs_waiters = 0; cs_waiter_list = NULL; args[0] = 0;
}
__declspec(dllexport) int run_tests(void) {
    reset();
    cs_enter(0); cs_enter(0);
    CHECK(MEM32(12) == 1 && MEM32(8) == 2 && MEM32(4) == 1);
    tid = 9; cs_leave(0);
    CHECK(logs == 1 && MEM32(8) == 2 && MEM32(12) == 1);
    CHECK(TryEnterCriticalSection() == 0);
    tid = 1; cs_leave(0);
    CHECK(MEM32(8) == 1 && MEM32(4) == 0 && !signals);
    cs_leave(0);
    CHECK(!MEM32(12) && !MEM32(8) && MEM32(4) == 0xFFFFFFFFu);

    /* Newest-first registration; unrelated and already released nodes skip. */
    reset(); cs_enter(0);
    cs_waiter oldest = { NULL, 0, 2, PTHREAD_COND_INITIALIZER, 0 };
    cs_waiter unrelated = { &oldest, 32, 3, PTHREAD_COND_INITIALIZER, 0 };
    cs_waiter middle = { &unrelated, 0, 4, PTHREAD_COND_INITIALIZER, 0 };
    cs_waiter newest = { &middle, 0, 5, PTHREAD_COND_INITIALIZER, 0 };
    cs_waiter_list = &newest; cs_waiters = 4;
    cs_leave(0);
    CHECK(MEM32(12) == 2 && MEM32(8) == 1 && MEM32(4) == 0);
    CHECK(oldest.released && oldest.cond.signals == 1 && signals == 1);
    CHECK(!unrelated.released && !middle.released && !newest.released);
    CHECK(TryEnterCriticalSection() == 0); /* releasing guest cannot steal */
    cs_leave(32); /* non-owner cannot disturb unrelated waiters */
    CHECK(signals == 1);
    tid = 2; cs_leave(0);
    CHECK(MEM32(12) == 4 && middle.released && signals == 2);
    tid = 4; cs_leave(0);
    CHECK(MEM32(12) == 5 && newest.released && signals == 3);
    tid = 5; cs_leave(0);
    CHECK(!MEM32(12) && signals == 3); /* only unrelated/already released remain */

    /* Release after registration but before cond_wait: no missed wake or
     * extra recursion when EnterCriticalSection resumes as the new owner. */
    reset(); cs_enter(0); tid = 2; mode = 1;
    cs_enter(0);
    CHECK(MEM32(12) == 2 && MEM32(8) == 1 && MEM32(4) == 0);
    CHECK(!waits && signals == 1 && destroys == 1 && !cs_waiters && !cs_waiter_list);
    CHECK(TryEnterCriticalSection() == 1 && MEM32(8) == 2);

    /* Spurious wake returns to the predicate loop until an actual handoff. */
    reset(); cs_enter(0); tid = 2;
    cs_enter(0);
    CHECK(waits == 2 && signals == 1 && destroys == 1);
    CHECK(MEM32(12) == 2 && MEM32(8) == 1 && !cs_waiters && !cs_waiter_list);
    cs_leave(0);
    CHECK(!MEM32(12));
    return 0;
}
"""
OUT.mkdir(parents=True, exist_ok=True)
harness = OUT / "P1-handoff-test.c"
dll = OUT / "P1-handoff-test.dll"
harness.write_text(prefix + declarations + functions + try_enter + tests, encoding="utf-8")
obj = OUT / "P1-handoff-test.obj"
subprocess.run([str(CLANG), "--target=x86_64-pc-windows-msvc",
                "-O2", "-fno-builtin", "-fno-stack-protector",
                "-c", str(harness), "-o", str(obj)], check=True)
subprocess.run([str(CLANG.with_name("ld.lld.exe")), "-flavor", "link",
                "/dll", "/noentry", "/nodefaultlib", str(obj),
                "/out:" + str(dll)], check=True)
result = ctypes.CDLL(str(dll)).run_tests()
assert result == 0, f"P1 harness assertion failed at generated C line {result}"
print("PASS: FIFO handoff, unrelated waiters, recursion, owner validation, TryEnter, early/spurious wakes, waiter teardown")
