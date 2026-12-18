/* The shader pool and the cache names of android/host (shader_ahead.inc, shader_names.inc) with a
 * stand-in compiler: answers must be those of the request itself, whatever the pool guessed.
 * Linux: cc -fsanitize=thread,undefined -g -pthread tests/test_shader_ahead.c && ./a.out DIRECTORY */
#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdarg.h>
#include <time.h>

#define SHADER_INCLUDES 128
#define DEVICE_COMPILER "test"
#define E_FAIL_ 0x80004005u
typedef struct { const char *error; } parse_error;
typedef struct { int error_count; parse_error *errors; } MOJOSHADER_parseData;
#define MOJOSHADER_PROFILE_GLSL "glsl"
static int parse_objects, machine_released, services, failures, compiled, stored_bin, stored_err;
static parse_error unusable = { "unusable" };
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); ++failures; } } while (0)

static const MOJOSHADER_parseData *MOJOSHADER_parse(const char *p, const char *m, const unsigned char *code, unsigned size,
    const void *a, unsigned b, const void *c, unsigned d, void *e, void *f, void *g)
{
    (void)p; (void)m; (void)size; (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g;
    MOJOSHADER_parseData *pd = calloc(1, sizeof *pd);
    if (strstr((const char *)code, "REJECT")) { pd->error_count = 1; pd->errors = &unusable; }
    __atomic_add_fetch(&parse_objects, 1, __ATOMIC_RELAXED);
    return pd;
}
static void MOJOSHADER_freeParseData(const MOJOSHADER_parseData *pd) { __atomic_sub_fetch(&parse_objects, 1, __ATOMIC_RELAXED); free((void *)pd); }
static uint64_t fnv(uint64_t h, const void *data, size_t n)
{
    for (const unsigned char *p = data; n--; ++p) h = (h ^ *p) * 0x100000001B3ull;
    return h;
}
static uint64_t void_perf_now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec; }
static void void_log(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); putchar('\n'); }
static void void_blocking_begin(void) { CHECK(!machine_released); machine_released = 1; }
static void void_blocking_end(void) { CHECK(machine_released); machine_released = 0; }
static void service(void) { CHECK(!machine_released); ++services; }
static void (*void_loading_service)(void) = service;

/* "Bytecode": everything the request says, in order. */
static int void_hlsl_compile(const char *source, size_t size, const char *entry, const char *profile, uint32_t flags,
    const char *const *names, const char *const *values, unsigned count, const char *const *include_names,
    const unsigned char *const *include_data, const uint32_t *include_sizes, unsigned includes, void **code, size_t *code_size, char **messages)
{
    char *text = NULL; size_t length = 0;
    FILE *f = open_memstream(&text, &length);
    fprintf(f, "%.*s|%s|%s|%u", (int)size, source, entry, profile, flags);
    for (unsigned i = 0; i < count; ++i) fprintf(f, "|%s=%s", names[i], values[i]);
    for (unsigned i = 0; i < includes; ++i) fprintf(f, "|%s:%.*s", include_names[i], (int)include_sizes[i], include_data[i]);
    fclose(f);
    usleep(1000 + (unsigned)(fnv(1, text, length) % 3000));
    __atomic_add_fetch(&compiled, 1, __ATOMIC_RELAXED);
    if (strstr(text, "BROKEN")) { *messages = strdup("error X3000: broken\n"); free(text); return 0; }
    *code = text; *code_size = length;
    return 1;
}

#include "../android/host/shader_names.inc"
static const char *directory;
static void cache_store(uint64_t key, const char *suffix, const void *head, size_t head_size, const void *data, size_t size)
{
    (void)head; (void)head_size; (void)data; (void)size;
    char name[64];
    snprintf(name, sizeof name, "%016llx.%s", (unsigned long long)key, suffix);
    names_add(name);
    __atomic_add_fetch(strstr(suffix, ".err") ? &stored_err : &stored_bin, 1, __ATOMIC_ACQ_REL);
}
#include "../android/host/shader_progress.inc"
#include "../android/host/shader_ahead.inc"

static void ask(const char *material, const char *material_macros, const char *factory, const char *function, const char *rest)
{
    char macros[512], expected[4096];
    snprintf(macros, sizeof macros, "%s%s", material_macros, rest);
    ahead_job *j = calloc(1, sizeof *j);
    j->source = ahead_intern("", "#include", 8);
    j->function = strdup(function); j->profile = strdup("ps_3_0"); j->macros = strdup(macros); j->flags = 7;
    j->include[0] = ahead_intern("Common.usf", "common", 6);
    j->include[1] = ahead_intern("Material.usf", material, (uint32_t)strlen(material));
    j->include[2] = ahead_intern("VertexFactory.usf", factory, (uint32_t)strlen(factory));
    j->include_count = 3;
    uint64_t key = j->key = ahead_key(j);
    char flat[512]; size_t n = 0;
    for (const char *c = macros; *c; ++c) { if (c == macros) flat[n++] = '|'; if (*c == '\n') { if (c[1]) flat[n++] = '|'; } else flat[n++] = *c; }
    flat[n] = 0;
    snprintf(expected, sizeof expected, "#include|%s|ps_3_0|7%s|Common.usf:common|Material.usf:%s|VertexFactory.usf:%s", function, flat, material, factory);
    j = ahead_answer(j);
    CHECK(j->key == key);
    if (strstr(expected, "BROKEN")) CHECK(!j->ok && !strcmp(j->messages, "error X3000: broken\n"));
    else if (strstr(expected, "REJECT")) CHECK(!j->ok && !j->code && strstr(j->messages, "unusable"));
    else CHECK(j->ok && j->code_size == strlen(expected) && !memcmp(j->code, expected, j->code_size));
    if (!j->messages) j->messages = strdup("");
    ahead_store(j);
}

/* The bar: moves all the time, never back, and is full only for the caller (the panel goes away). */
static void progress_test(void)
{
    static const uint32_t shaders[] = { 250, 40, 40, 3, 40, 120, 40, 40, 1, 40 };
    enum { N = sizeof shaders / sizeof *shaders };
    for (int error = -50; error <= 100; error += 50) {        /* the costs named before are wrong by so many percent */
        shader_progress p = {0};
        uint64_t paid = 0, all = 0, rest = 0;
        uint32_t before = 0, longest = 0, still = 0;
        for (int i = 0; i < N; ++i) all += shaders[i] * (i ? 1u : 6u);
        for (int i = 0; i < N; ++i) {
            rest = 0;
            for (int k = i + 1; k < N; ++k) rest += shaders[k];
            uint64_t now = shaders[i] * (i ? 1u : 6u);
            progress_material(&p, now * (uint64_t)(100 + error) / 100, rest * (uint64_t)(100 + error) / 100, (uint32_t)i, N);
            for (uint32_t k = 0; k < shaders[i]; ++k) {
                progress_shader(&p, i ? 1 : 6);
                paid += i ? 1 : 6;
                CHECK(p.position >= before && p.position <= PROGRESS_LAST);
                if (!error) CHECK(p.position + 12 >= paid * PROGRESS_FULL / all && p.position <= paid * PROGRESS_FULL / all);
                still = p.position == before ? still + 1 : 0;
                if (still > longest && paid * 10 < all * 9) longest = still;
                before = p.position;
            }
        }
        CHECK(before >= 900 && p.shaders == 614 && p.done == N - 1 && p.total == N);
        if (!error) CHECK(longest < 8);
        uint64_t packed = progress_pack(&p);
        CHECK(packed >> 42 == 614 && (packed >> 26 & 0xFFFF) == N - 1 && (packed >> 10 & 0xFFFF) == N && (packed & 1023) == before);
    }
    shader_progress none = {0};                               /* nothing known of the load: no position */
    progress_material(&none, 0, 0, 0, 0);
    progress_shader(&none, 1);
    CHECK(progress_pack(&none) == 1ull << 42);
}

int main(int argc, char **argv)
{
    directory = argc > 1 ? argv[1] : ".";
    char path[1200];
    snprintf(path, sizeof path, "%s/00000000000000AB.bin", directory);
    FILE *f = fopen(path, "wb"); CHECK(f != NULL); if (f) fclose(f);
    CHECK(names_may_have(directory, "00000000000000ab.bin"));      /* the storage ignores case */
    CHECK(!names_may_have(directory, "00000000000000ab.err"));
    unlink(path);

    int asked = 0;
    for (int m = 0; m < 24; ++m) {
        char material[64], function[16], macros[96];
        snprintf(material, sizeof material, "material %d%s", m, m == 9 ? " BROKEN" : m == 11 ? " REJECT" : "");
        snprintf(macros, sizeof macros, "MATERIAL_TWOSIDED=%d\nWORLD_COORDS=1\n", m % 3 == 0);
        for (int v = 0; v < 3; ++v) for (int s = 0; s < 12; ++s) {
            if ((m + s) % 7 == 3) continue;                        /* not every material asks for all */
            snprintf(function, sizeof function, "Main%d", s);
            ask(material, macros, v == 0 ? "local" : v == 1 ? "skin" : "terrain", function, s & 1 ? "LIGHT=1\nMATERIALS=no\n" : "");
            ++asked;
        }
    }
    printf("asked %d: guessed %llu, used %llu, not guessed %llu, compiled %d, services %d\n", asked, (unsigned long long)ahead_guesses,
        (unsigned long long)ahead_hits, (unsigned long long)ahead_misses, compiled, services);
    CHECK(ahead_hits + ahead_misses == (uint64_t)asked);
    CHECK(ahead_hits > (uint64_t)asked * 7 / 10);
    for (int i = 0; i < 500 && __atomic_load_n(&stored_bin, __ATOMIC_ACQUIRE) + __atomic_load_n(&stored_err, __ATOMIC_ACQUIRE) < asked; ++i) usleep(10000);
    CHECK(__atomic_load_n(&stored_bin, __ATOMIC_ACQUIRE) + __atomic_load_n(&stored_err, __ATOMIC_ACQUIRE) == asked);
    CHECK(!parse_objects);
    size_t before = names_count;
    for (int i = 0; i < 20000; ++i) { char name[32]; snprintf(name, sizeof name, "%016x.bin", i); names_add(name); }   /* one, ab, is known */
    CHECK(names_count == before + 19999);
    int missing = 0;
    for (int i = 0; i < 20000; ++i) { char name[32]; snprintf(name, sizeof name, "%016x.bin", i); missing += !names_may_have(directory, name); }
    CHECK(!missing && !names_may_have(directory, "0000000000004e20.bin"));
    names_distrust();
    CHECK(names_may_have(directory, "0000000000004e20.bin"));
    progress_test();
    puts(failures ? "FAILED" : "passed");
    return failures != 0;
}
