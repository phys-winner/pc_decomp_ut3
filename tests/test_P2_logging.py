"""Run the production logging section on a POSIX host; no game/device required."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "android/host/core.c").read_text()
logging = source[source.index("static pthread_mutex_t log_lock"):source.index(
    "/* ------------------------------------------------------------- dispatch */")]
prefix = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static int mode;
static int start(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *p)
{
    if (mode == 1) return EAGAIN;
    if (mode == 2) { *t = pthread_self(); return 0; }
    return pthread_create(t, a, f, p);
}
static int detach(pthread_t t) { return mode == 2 ? 0 : pthread_detach(t); }
int void_native_worker_affinity_apply(void) { return 0; }
#define pthread_create start
#define pthread_detach detach
/* Exercise Android's stderr guard while recording logcat calls. */
#define __ANDROID__ 1
#define UT3_ANDROID_APP 1
#define ANDROID_LOG_INFO 4
static unsigned logcat_lines;
static int __android_log_write(int priority, const char *tag, const char *line)
{ (void)priority; (void)tag; (void)line; ++logcat_lines; return 0; }
'''
suffix = r'''
#undef pthread_create
#undef pthread_detach
static void check_file(const char *path, const char *expected)
{
    FILE *f = fopen(path, "r"); assert(f);
    size_t n = strlen(expected);
    char *data = calloc(n + 2, 1); assert(data);
    assert(fread(data, 1, n + 1, f) == n);
    assert(!memcmp(data, expected, n));
    free(data); fclose(f);
}
static void *producer(void *arg)
{
    for (int i = 0; i < 12000; ++i) void_log("worker %ld %d", (long)arg, i);
    return NULL;
}
int main(int argc, char **argv)
{
    assert(argc == 2); mode = atoi(argv[1]);
    void_log_open("./session.log");
    void_log("first");
    if (mode == 1) {
        assert(!log_writer_running);
        check_file("session.log", "first\n");
    } else if (mode == 2) {
        assert(log_writer_running && log_ring_head == 6 && log_ring_tail == 0);
        check_file("session.log", "");
        void_log_flush();
        check_file("session.log", "first\n");
        /* More than one full ring, with byte-for-byte ordering verification. */
        char line[2048]; memset(line, 'x', sizeof line - 1); line[2047] = 0;
        for (int i = 0; i < 1100; ++i) void_log("%s", line);
        assert(log_ring_tail > 0);
        void_log_flush();
        FILE *f = fopen("session.log", "r"); assert(f);
        assert(fseek(f, 6, SEEK_SET) == 0);
        for (int i = 0; i < 1100; ++i) {
            for (int j = 0; j < 2047; ++j) assert(fgetc(f) == 'x');
            assert(fgetc(f) == '\n');
        }
        assert(fgetc(f) == EOF); fclose(f);
        /* Reopen drains to the old descriptor; the new file starts empty. */
        void_log("old tail");
        void_log_open("./next.log");
        check_file("next.log", "");
        void_log("queued before signal");
        uint64_t tail = log_ring_tail;
        void_crash_signal(SIGSEGV, 1, 2, 3, 4, 5, 6);
        assert(log_ring_tail == tail); /* signal never rewinds the writer */
        f = fopen("next.log", "r"); assert(f);
        char buf[1024] = {0}; assert(fread(buf, 1, sizeof buf - 1, f) > 0); fclose(f);
        assert(strstr(buf, "queued before signal\nNative crash: SIGSEGV\n") == buf);
        f = fopen("ut3-crash.txt", "r"); assert(f);
        memset(buf, 0, sizeof buf);
        assert(fread(buf, 1, sizeof buf - 1, f) > 0); fclose(f);
        assert(strstr(buf, "Native crash: SIGSEGV\n") == buf);
        __atomic_store_n(&log_crash_mode, 1, __ATOMIC_RELAXED);
        void_log("fatal write-through");
        assert(log_ring_head == log_ring_tail);
    } else {
        pthread_t threads[4];
        for (long i = 0; i < 4; ++i) assert(!pthread_create(&threads[i], NULL, producer, (void *)i));
        for (int i = 0; i < 4; ++i) pthread_join(threads[i], NULL);
        void_log_flush();
        FILE *f = fopen("session.log", "r"); assert(f);
        char line[128]; int next[4] = {0};
        assert(fgets(line, sizeof line, f) && !strcmp(line, "first\n"));
        while (fgets(line, sizeof line, f)) {
            int thread, sequence;
            assert(sscanf(line, "worker %d %d", &thread, &sequence) == 2);
            assert(thread >= 0 && thread < 4 && sequence == next[thread]++);
        }
        for (int i = 0; i < 4; ++i) assert(next[i] == 12000);
        assert(logcat_lines == 48001); fclose(f);
        /* No explicit flush: the real 20 ms worker must eventually persist it. */
        void_log_open("./timer.log");
        void_log("timer drain");
        for (int i = 0; i < 200 && log_ring_head != __atomic_load_n(&log_ring_tail, __ATOMIC_ACQUIRE); ++i)
            usleep(10000);
        check_file("timer.log", "timer drain\n");
    }
    void_log_open(NULL);
    assert(log_fd == -1);
    return 0;
}
'''

out = ROOT / "build/relay-20261202/P2-obj"
out.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix="P2-test-", dir=out) as folder:
    folder = Path(folder)
    unit = folder / "logging.c"
    unit.write_text(prefix + logging + suffix)
    exe = folder / "logging-test"
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-pthread", "-I" + str(ROOT / "android/host"), str(unit), "-o", str(exe)], check=True)
    for mode in (0, 1, 2):
        run = folder / str(mode)
        run.mkdir()
        subprocess.run([str(exe), str(mode)], cwd=run, check=True, timeout=30)
        print(f"P2 logging mode {mode}: PASS")
