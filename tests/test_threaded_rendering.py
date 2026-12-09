"""Run the production launch switch/formatting and movie-thread gate on the PC."""
import importlib.util
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]


class ThreadedRenderingTest(unittest.TestCase):
    def test_launch_and_movie_gate(self):
        launch = (ROOT / 'android/host/android_main.c').read_text()
        begin = launch.index('    char threaded_path[1100];')
        end = launch.index('    if (command_size < 0', begin)
        loading = (ROOT / 'android/host/loading.c').read_text()
        gate = loading[loading.index('static int one_thread = -1;'):
                       loading.index('/* FFullScreenMovieBink::GameThreadWaitForMovie')]
        source = r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
static char line[256];
static int benchmark_start, render_width=1280, render_height=720, fixed_seed;
static int skip_intro(void) { return 0; }
static char *make_line(const char *data_dir) {
/* LAUNCH */
    assert(command_size > 0 && command_size < sizeof command_line);
    strcpy(line, command_line);
    return line;
}
static unsigned flags[2], g_esp, original_calls;
#define GIS_THREADED_RENDERING 0
#define GUSE_THREADED_RENDERING 1
#define MEM32(n) flags[n]
static unsigned void_thread_id(void) { return 260; }
static void void_log(const char *fmt, ...) { (void)fmt; }
static void __real_sub_00C12290(void) { ++original_calls; }
static char *test_getenv(const char *name) { (void)name; return line; }
static const char *strcasestr(const char *s, const char *needle) {
    size_t n=strlen(needle);
    for (; *s; ++s) if (!_strnicmp(s, needle, n)) return s;
    return NULL;
}
#define getenv test_getenv
/* GATE */
int main(int argc, char **argv) {
    assert(argc == 2);
    const char *dir=argv[1];
    char path[1100];
    snprintf(path,sizeof path,"%s/ut3-threaded-rendering",dir);
    const char *values[]={NULL,"0","1","1\n","","2"," 1"};
    for (unsigned i=0;i<sizeof values/sizeof values[0];++i) {
        if (values[i]) {
            FILE *f=fopen(path,"wb"); assert(f);
            fputs(values[i],f); fclose(f);
        }
        int enabled=values[i] && values[i][0]=='1';
        make_line(dir);
        char expected[256];
        snprintf(expected,sizeof expected,
          "\"C:\\Games\\UT3\\Binaries\\UT3.exe\" UTFrontEnd -nosplash -forcelogflush%s -ResX=1280 -ResY=720",
          enabled ? "" : " -onethread");
        assert(!strcmp(line,expected));
        one_thread=-1; flags[0]=0; flags[1]=1; g_esp=100; original_calls=0;
        __wrap_sub_00C12290();
        assert(original_calls==(enabled ? 1u : 0u));
        assert(g_esp==(enabled ? 100u : 104u));
        assert(flags[1]==(enabled ? 1u : 0u));
        flags[0]=1; original_calls=0;
        __wrap_sub_00C12290(); assert(original_calls==1);
    }
    benchmark_start=1; fixed_seed=1;
    make_line(dir);
    assert(strstr(line,"WAR-Torlan?NumPlay=32?SpectatorOnly=1?QuickStart=1 -nosplash -nomovie"));
    assert(strstr(line," -fixedseed"));
    puts("PASS production launch default/0/1/newline/invalid switches, benchmark, movie thread gate");
    return 0;
}
'''.replace('/* LAUNCH */', launch[begin:end]).replace('/* GATE */', gate)
        spec = importlib.util.spec_from_file_location('threaded_host', ROOT / 'tests/host_environment.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        env, linker = module.environment('x64')
        import tempfile
        with tempfile.TemporaryDirectory(prefix='ut3-threaded-') as tmp:
            out = Path(tmp)
            (out / 'test.c').write_text(source)
            commands = [
                [str(module.CLANG), '/nologo', '/O2', '/std:c11', '/D_CRT_SECURE_NO_WARNINGS',
                 '/clang:--target=x86_64-pc-windows-msvc', '/c', str(out / 'test.c'), '/Fo' + str(out / 'test.obj')],
                [str(linker), '/nologo', str(out / 'test.obj'), '/OUT:' + str(out / 'test.exe')],
                [str(out / 'test.exe'), str(out)],
            ]
            for command in commands:
                result = subprocess.run(command, cwd=ROOT, env=env, capture_output=True, timeout=30)
                self.assertEqual(result.returncode, 0, (result.stdout + result.stderr).decode(errors='replace'))
            print(result.stdout.decode().strip())


if __name__ == '__main__':
    unittest.main()
