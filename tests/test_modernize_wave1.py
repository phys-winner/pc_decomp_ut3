"""Host-run production ADPF budget and native-worker affinity readback."""
from pathlib import Path
import subprocess
import unittest

from tests.host_environment import CLANG, environment
from tests.test_render_thread_cores import function

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'verify/relay-20261208/w4-host-tests'


class ModernizeWave1Test(unittest.TestCase):
    def test_budget_and_affinity_readback(self):
        adpf = (ROOT / 'android/host/adpf.c').read_text()
        threads = (ROOT / 'android/host/threads.c').read_text()
        budget = adpf[adpf.index('static int64_t adpf_target_ns'):adpf.index(';', adpf.index('static int64_t adpf_target_ns')) + 1]
        source = r'''
#include <assert.h>
#include <stdint.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
typedef unsigned cpu_set_t;
#define CPU_EQUAL(a,b) (*(a)==*(b))
#define __thread __declspec(thread)
static int big_cores_once, native_worker_original_valid=1;
static cpu_set_t native_worker_original_mask=0xf0;
static struct { int depth; } guest;
static void *dummy;
#define t_self (&guest)
static int fail_set, fail_get, clip, logs, sets;
static void big_cores_init(void) {}
static void pthread_once(int *once, void (*fn)(void)) {(void)once;fn();}
static void void_log(const char *fmt, ...) {(void)fmt;++logs;}
static int sched_setaffinity(int tid, size_t size, const cpu_set_t *mask) {
    (void)tid;(void)size;(void)mask;++sets;errno=EACCES;return fail_set?-1:0;
}
static int sched_getaffinity(int tid, size_t size, cpu_set_t *mask) {
    (void)tid;(void)size;*mask=clip?0x30:0xf0;errno=EACCES;return fail_get?-1:0;
}
/* BUDGET */
/* SET_TARGET */
/* APPLY */
int main(void) {
    assert(adpf_target_ns==12500000);
    const int fps[]={1,30,45,60,90,120,144,1000};
    for(unsigned i=0;i<sizeof fps/sizeof *fps;++i) {
        ut3_adpf_set_target(fps[i]);assert(adpf_target_ns==INT64_C(750000000)/fps[i]);
    }
    ut3_adpf_set_target(0);assert(adpf_target_ns==750000);
    ut3_adpf_set_target(-1);ut3_adpf_set_target(1001);assert(adpf_target_ns==750000);
    errno=ERANGE;assert(void_native_worker_affinity_apply()==1&&errno==ERANGE);
    clip=1;assert(!void_native_worker_affinity_apply()&&errno==ERANGE&&logs==1);
    assert(!void_native_worker_affinity_apply()&&logs==1);
    clip=0;fail_get=1;assert(!void_native_worker_affinity_apply()&&logs==1);
    fail_get=0;fail_set=1;assert(!void_native_worker_affinity_apply()&&errno==ERANGE);
    fail_set=0;guest.depth=1;int before=sets;
    assert(!void_native_worker_affinity_apply()&&sets==before&&errno==ERANGE);
    guest.depth=0;native_worker_original_valid=0;
    assert(!void_native_worker_affinity_apply()&&sets==before&&errno==ERANGE);
    puts("PASS 75-percent ADPF budgets; affinity success, clipping, read failure, once-only logging, set failure, guest guard and errno");
    return 0;
}
'''
        source = source.replace('/* BUDGET */', budget).replace('/* SET_TARGET */', function(adpf, 'void ut3_adpf_set_target(')).replace('/* APPLY */', function(threads, 'int void_native_worker_affinity_apply('))
        OUT.mkdir(parents=True, exist_ok=True)
        (OUT / 'probe.c').write_text(source)
        env, linker = environment('x64')
        for command in ([CLANG, '/nologo', '/O2', '/std:c11', '/D_CRT_SECURE_NO_WARNINGS', '/c', 'probe.c', '/Foprobe.obj'],
                        [linker, '/nologo', 'probe.obj', '/OUT:probe.exe'], [OUT / 'probe.exe']):
            result = subprocess.run(list(map(str, command)), cwd=OUT, env=env, capture_output=True, timeout=60)
            self.assertEqual(result.returncode, 0, (result.stdout + result.stderr).decode(errors='replace'))
        print(result.stdout.decode().strip())


if __name__ == '__main__':
    unittest.main()
