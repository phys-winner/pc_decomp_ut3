"""POSIX production-code probes for F1; run under WSL with python3 -B."""
import ast
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build/relay-20261202/F1-obj"
OUT.mkdir(parents=True, exist_ok=True)


def section(text, start, end):
    return text[text.index(start):text.index(end, text.index(start))]


def run_probe(folder, name, text, expected_stderr=""):
    unit = folder / (name + ".c")
    unit.write_text(text)
    exe = folder / name
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-function", "-Wno-unused-variable", "-pthread",
                    "-I" + str(ROOT / "android/host"), str(unit), "-o", str(exe)], check=True)
    result = subprocess.run([str(exe)], cwd=folder, check=True, timeout=15,
                            capture_output=True, text=True)
    assert result.stderr == expected_stderr, result.stderr
    print(name + ": PASS")


core = (ROOT / "android/host/core.c").read_text()
logging = section(core, "static pthread_mutex_t log_lock", "/* ------------------------------------------------------------- dispatch */")
tree = ast.parse((ROOT / "tests/test_P2_logging.py").read_text())
prefix = next(ast.literal_eval(n.value) for n in tree.body
              if isinstance(n, ast.Assign) and any(isinstance(t, ast.Name) and t.id == "prefix" for t in n.targets))
inject_write = r'''
static int fail_write, write_calls;
static ssize_t test_write(int fd, const void *p, size_t n)
{
    ++write_calls;
    if (fail_write == 1) {
        if (write_calls == 1) return write(fd, p, 1);
        errno = ENOSPC; return -1;
    }
    if (fail_write == 2) { errno = EINTR; return -1; }
    return write(fd, p, n);
}
#define write test_write
'''
log_test = r'''
int main(void)
{
    mode = 2; void_log_open("./errors.log");
    void_log("abc");
    fail_write = 1; write_calls = 0;
    void_log_flush();
    assert(log_ring_tail == 1 && log_ring_head == 4);
    assert(!memcmp(log_ring + 1, "bc\n", 3));
    fail_write = 2; write_calls = 0;
    void_log_flush();
    assert(log_ring_tail == 1 && write_calls == 8);
    /* Permanent storage errors fill the ring, drop incoming lines, and return. */
    fail_write = 1; write_calls = 2;
    char line[2048]; memset(line, 'z', sizeof line - 1); line[2047] = 0;
    for (int i = 0; i < 600; ++i) void_log("%s", line);
    assert(log_dropped_bytes > 0);
    assert(log_ring_head - log_ring_tail <= LOG_RING_SIZE);
    assert(!memcmp(log_ring, "abc\n", 4));
    /* Busy signal drains perform no session write and still record the journal. */
    fail_write = 0;
    assert(log_try_claim());
    int calls = write_calls;
    void_crash_signal(SIGSEGV, 1, 2, 3, 4, 5, 6);
    assert(write_calls == calls + 2); /* two journal writes, no session I/O */
    log_unclaim();
    fail_write = 0; void_log_flush();
    assert(log_ring_head == log_ring_tail);
    FILE *f = fopen("errors.log", "r"); assert(f);
    char first[5] = {0}; assert(fread(first, 1, 4, f) == 4);
    assert(!strcmp(first, "abc\n")); fclose(f);
    void_log_open(NULL);
    return 0;
}
'''

files = (ROOT / "android/host/files.c").read_text()
threads = (ROOT / "android/host/threads.c").read_text()
file_prefix = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
static int fail_scan;
static int fail_readdir;
static DIR *test_opendir(const char *p)
{ if (fail_scan) { --fail_scan; errno = EMFILE; return NULL; } return opendir(p); }
static struct dirent *test_readdir(DIR *d)
{ if (fail_readdir) { fail_readdir = 0; errno = EIO; return NULL; } return readdir(d); }
#define opendir test_opendir
#define readdir test_readdir
#define ERROR_FILE_NOT_FOUND_ 2
#define ERROR_PATH_NOT_FOUND_ 3
#define ERROR_INVALID_HANDLE_ 6
#define ERROR_ACCESS_DENIED_ 5
#define VOID_OBJ_FILE 1
#define VOID_OBJ_NONE 0
#define VOID_OBJ_THREAD 2
typedef struct void_object {
    int kind, refs, signaled;
    void (*destroy)(struct void_object *);
    void *data;
} void_object;
static struct { void_object *object; } self_thread;
static __typeof__(&self_thread) void_thread_self(void) { return &self_thread; }
static _Noreturn void void_fatal(const char *fmt, ...) { (void)fmt; abort(); }
static void void_log(const char *fmt, ...) { (void)fmt; }
static uint32_t void_errno_to_win32(int e) { return e == ENOENT ? 2 : 5; }
static void void_blocking_begin(void);
static void void_blocking_end(void);
static void void_set_last_error(uint32_t e) { (void)e; }
static uint32_t args[5];
static _Alignas(8) unsigned char memory[4096];
#define ARG(i) args[i]
#define GPTR(a) (memory + (a))
#define MEM32(a) (*(uint32_t *)GPTR(a))
#define WINAPI_EXPORT(d,n,c) static uint32_t n##_impl(void)
'''
file_chunks = section(files, "#define WIN_MAX_PATH", "static void mkdirs")
file_chunks += section(files, "/* Normalize a Windows path", "uint32_t void_cwd_get")
file_chunks += section(threads, "#define MAX_HANDLES", "static int event_handle_allows")
file_chunks += section(files, "/* ----------------------------------------------------------- file objects */", "int void_file_host_fd")
file_stubs = r'''
static void console_write(file_t *f, const uint8_t *p, uint32_t n)
{ (void)f; (void)p; (void)n; }
static int zip_lookup(const char *p, const zm_entry **e) { (void)p; (void)e; return 0; }
static void zip_stat(const zm_entry *e, struct stat *st) { (void)e; (void)st; abort(); }
static uint32_t close_on_begin;
static int open_fd;
static void void_blocking_begin(void)
{
    if (close_on_begin) {
        uint32_t h = close_on_begin; close_on_begin = 0;
        assert(void_handle_close(h));
        assert(fcntl(open_fd, F_GETFD) >= 0);
    }
}
static void void_blocking_end(void) { }
'''
file_chunks += file_stubs + section(files, "WINAPI_EXPORT(K32, WriteFile, 5)", "WINAPI_EXPORT(K32, SetFilePointer,")
file_chunks += section(files, "static uint32_t stat_guest_path_lookup", "static uint32_t attributes_of")
file_test = r'''
int main(void)
{
    char root[] = "/tmp/ut3-F1-files-XXXXXX"; assert(mkdtemp(root));
    snprintf(game_root, sizeof game_root, "%s", root);
    mounts[0].win = "C:\\Games\\UT3";
    snprintf(mounts[0].host, sizeof mounts[0].host, "%s", root); mount_count = 1;
    char cooked[1024]; snprintf(cooked, sizeof cooked, "%s/CookedPC", root);
    assert(!mkdir(cooked, 0700));
    struct stat st;
    fail_scan = 2;
    assert(stat_guest_path("C:\\Games\\UT3\\cookedpc", &st) != 0);
    assert(!stat_guest_path("C:\\Games\\UT3\\cookedpc", &st));
    listing_forget(root); fail_readdir = 1;
    assert(!stat_guest_path("C:\\Games\\UT3\\cookedpc", &st));
    assert(stat_miss_uncertain); /* a failed listing was discarded */
    /* A listed symlink whose target is temporarily missing must stay live. */
    char linkpath[1024], target[1024];
    snprintf(linkpath, sizeof linkpath, "%s/mod", root);
    snprintf(target, sizeof target, "%s/target", root);
    assert(!symlink("target", linkpath)); listing_forget(root);
    assert(stat_guest_path("C:\\Games\\UT3\\mod", &st) == 2);
    int fd = open(target, O_CREAT | O_WRONLY, 0600); assert(fd >= 0); close(fd);
    assert(!stat_guest_path("C:\\Games\\UT3\\mod", &st));
    assert(stat_guest_path("C:\\Games\\UT3\\absent", &st) == 2);
    assert(stat_miss_confirmed && !stat_miss_uncertain);
    unsigned long loads = listing_loads;
    assert(stat_guest_path("C:\\Games\\UT3\\absent", &st) == 2);
    assert(listing_loads == loads);
    /* Saturate every guest handle slot, then close the write's handle during I/O. */
    open_fd = open(target, O_RDWR); assert(open_fd >= 0);
    uint32_t h = file_handle(open_fd, NULL, 0);
    void_object dummy = {0};
    for (unsigned i = 1; i < MAX_HANDLES; ++i) if (!handles[i]) handles[i] = &dummy;
    file_t *file = file_get(h);
    file->keep_times = 2; file->kept_times[1].tv_sec = 123;
    args[0] = h; args[1] = 128; args[2] = 0;
    assert(WriteFile_impl() == 1 && file_get(h) == file);
    args[2] = 3;
    memcpy(memory + 128, "abc", 3); close_on_begin = h;
    assert(WriteFile_impl() == 1);
    assert(fcntl(open_fd, F_GETFD) == -1 && errno == EBADF);
    fd = open(target, O_RDONLY); assert(fd >= 0);
    char result[4] = {0}; assert(read(fd, result, 3) == 3 && !strcmp(result, "abc")); close(fd);
    assert(!stat(target, &st) && st.st_mtim.tv_sec == 123);
    assert(!unlink(linkpath)); assert(!unlink(target));
    assert(!rmdir(cooked)); assert(!rmdir(root));
    return 0;
}
'''

with tempfile.TemporaryDirectory(prefix="F1-test-", dir=OUT) as folder:
    folder = Path(folder)
    run_probe(folder, "logging-errors", prefix + inject_write + logging + log_test)
    run_probe(folder, "files-errors", file_prefix + file_chunks + file_test)
    stderr_probe = r'''
static unsigned flush_calls;
static int test_fflush(FILE *f) { assert(f == stderr); ++flush_calls; return fflush(f); }
#define fflush test_fflush
'''
    stderr_main = r'''
int main(void)
{
    void_log("stderr probe"); void_log_flush();
#ifdef UT3_ANDROID_APP
    assert(flush_calls == 0);
#else
    assert(flush_calls == 1);
#endif
    return 0;
}
'''
    run_probe(folder, "stderr-app", prefix + stderr_probe + logging + stderr_main)
    run_probe(folder, "stderr-standalone", prefix.replace("#define UT3_ANDROID_APP 1", "")
              + stderr_probe + logging + stderr_main, "stderr probe\n")
