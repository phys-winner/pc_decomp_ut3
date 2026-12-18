/* Shaders no cache holds, compiled by a pool of threads (included by d3dx9.c).
 *
 * UE3 compiles a material's shaders one after another and needs each answer before it asks for the
 * next, so on the game's thread alone a custom map with 90 uncached materials takes minutes. The
 * requests repeat, though: for every material the same shader types of a vertex factory are asked
 * for, and only Material.usf and the MATERIAL* macros differ. Each request is kept as a template;
 * when a new material asks for its first shader of a vertex factory, the pool compiles the whole
 * group ahead with that material's Material.usf and macros. An answer is used only when its full
 * content key (shader_service) equals the key of the game's own request, so a wrong guess costs
 * processor time and never changes a result. No thread of the pool touches guest memory. */
#include <pthread.h>
#include <sched.h>
#include <time.h>

typedef struct { int refs; uint64_t hash; uint32_t size; char name[256]; uint8_t data[]; } ahead_text;
enum { AHEAD_COMPILE, AHEAD_STORE };
enum { AHEAD_QUEUED, AHEAD_RUNNING, AHEAD_DONE };
typedef struct ahead_job {
    struct ahead_job *next_queued, *next;
    int kind, state, wanted, ok;
    uint64_t key, material, took;
    ahead_text *source, *include[SHADER_INCLUDES];
    int include_count;
    char *function, *profile;
    uint32_t flags;
    char *macros;                          /* "NAME=value\n" lines, as in the key */
    void *code; size_t code_size; char *messages;
} ahead_job;

typedef struct {
    ahead_text *source, *include[SHADER_INCLUDES];       /* include[material_index] is NULL */
    int include_count, material_index;
    char *function, *profile, *macros;                    /* macros without the material's */
    uint32_t flags;
    uint64_t identity;
} ahead_template;
typedef struct { uint64_t material_class, factory; ahead_template *item; int count, capacity, next; } ahead_group;

static pthread_mutex_t ahead_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ahead_work = PTHREAD_COND_INITIALIZER, ahead_done = PTHREAD_COND_INITIALIZER;
static ahead_job *ahead_first, *ahead_last, *ahead_jobs;  /* the queue; every compile job not yet taken */
static int ahead_threads, ahead_waiting;                  /* pool size; queued compile jobs */
/* The game's thread only: */
static ahead_group *ahead_groups;
static int ahead_group_count, ahead_current = -1;
static uint64_t ahead_material, ahead_started_groups[64];
static int ahead_started_count;
static uint64_t ahead_hits, ahead_misses, ahead_guesses;

static ahead_text *ahead_text_new(const char *name, const void *data, uint32_t size)
{
    ahead_text *t = (ahead_text *)malloc(sizeof *t + size + 1);
    if (!t) return NULL;
    t->refs = 1; t->size = size;
    snprintf(t->name, sizeof t->name, "%s", name);
    memcpy(t->data, data, size);
    t->data[size] = 0;
    t->hash = fnv(0xCBF29CE484222325ull, data, size);
    return t;
}
static ahead_text *ahead_ref(ahead_text *t) { if (t) __atomic_add_fetch(&t->refs, 1, __ATOMIC_RELAXED); return t; }
static void ahead_unref(ahead_text *t) { if (t && !__atomic_sub_fetch(&t->refs, 1, __ATOMIC_ACQ_REL)) free(t); }

/* The common files are the same for every request: share one copy of equal texts. */
static ahead_text *ahead_intern(const char *name, const void *data, uint32_t size)
{
    static ahead_text *recent[64];
    static unsigned at;
    for (unsigned i = 0; i < 64; ++i)
        if (recent[i] && recent[i]->size == size && !strcmp(recent[i]->name, name) && !memcmp(recent[i]->data, data, size))
            return ahead_ref(recent[i]);
    ahead_text *t = ahead_text_new(name, data, size);
    if (!t) return NULL;
    ahead_unref(recent[at]);
    recent[at] = ahead_ref(t);
    at = (at + 1) % 64;
    return t;
}

static void ahead_job_free(ahead_job *j)
{
    if (!j) return;
    ahead_unref(j->source);
    for (int i = 0; i < j->include_count; ++i) ahead_unref(j->include[i]);
    free(j->function); free(j->profile); free(j->macros); free(j->code); free(j->messages); free(j);
}

/* The key shader_service computes, from a job's own copies. */
static uint64_t ahead_key(const ahead_job *j)
{
    uint64_t h = fnv(0xCBF29CE484222325ull, j->source->data, j->source->size);
    h = fnv(h, "\0", 1);
    h = fnv(h, j->macros, strlen(j->macros));
    h = fnv(h, j->function, strlen(j->function) + 1);
    h = fnv(h, j->profile, strlen(j->profile) + 1);
    h = fnv(h, &j->flags, 4);
    for (int i = 0; i < j->include_count; ++i) {
        h = fnv(h, j->include[i]->name, strlen(j->include[i]->name) + 1);
        h = fnv(h, &j->include[i]->size, 4);
        h = fnv(h, j->include[i]->data, j->include[i]->size);
    }
    return h;
}

static void ahead_compile(ahead_job *j)
{
    const char *names[256], *values[256], *include_names[SHADER_INCLUDES];
    const unsigned char *include_data[SHADER_INCLUDES];
    uint32_t include_sizes[SHADER_INCLUDES];
    unsigned count = 0;
    uint64_t started = void_perf_now_ns();
    char *macros = strdup(j->macros);
    for (char *line = macros; line && *line && count < 256;) {
        char *end = strchr(line, '\n'), *equals = strchr(line, '=');
        if (!end || !equals || equals > end) break;
        *end = *equals = 0;
        names[count] = line; values[count++] = equals + 1;
        line = end + 1;
    }
    for (int i = 0; i < j->include_count; ++i) {
        include_names[i] = j->include[i]->name;
        include_data[i] = j->include[i]->data;
        include_sizes[i] = j->include[i]->size;
    }
    j->ok = macros && void_hlsl_compile((const char *)j->source->data, j->source->size, j->function, j->profile, j->flags,
        names, values, count, include_names, include_data, include_sizes, (unsigned)j->include_count,
        &j->code, &j->code_size, &j->messages);
    if (j->ok) {
        /* The bytecode must suit MojoShader too: the GLES renderer translates it, and UE3 stops
         * with appError when D3DXDisassembleShader (MojoShader's D3D profile here) fails on a
         * shader it compiled. Bytecode MojoShader rejects is a compile error instead: UE3 then
         * draws the material with its default one, as for any shader Windows does not compile. */
        const MOJOSHADER_parseData *pd = MOJOSHADER_parse(MOJOSHADER_PROFILE_GLSL, "main", (const unsigned char *)j->code,
            (unsigned)j->code_size, NULL, 0, NULL, 0, NULL, NULL, NULL);
        if (!pd || pd->error_count) {
            char text[600];
            snprintf(text, sizeof text, "error X0000: the device's compiler made bytecode the port cannot translate: %s\n",
                pd && pd->error_count && pd->errors[0].error ? pd->errors[0].error : "MojoShader parse failed");
            free(j->messages);
            j->messages = strdup(text);
            free(j->code);
            j->code = NULL;
            j->ok = 0;
        }
        if (pd) MOJOSHADER_freeParseData(pd);
    }
    free(macros);
    j->took = void_perf_now_ns() - started;
}

static void *ahead_thread(void *unused)
{
    (void)unused;
    pthread_setname_np(pthread_self(), "UT3Shaders");
    cpu_set_t all;                         /* not the one core the guest's threads are kept on */
    CPU_ZERO(&all);
    for (long i = 0, n = sysconf(_SC_NPROCESSORS_CONF); i < n && i < CPU_SETSIZE; ++i) CPU_SET((int)i, &all);
    sched_setaffinity(0, sizeof all, &all);
    pthread_mutex_lock(&ahead_lock);
    for (;;) {
        while (!ahead_first) pthread_cond_wait(&ahead_work, &ahead_lock);
        ahead_job *j = ahead_first;
        ahead_first = j->next_queued;
        if (!ahead_first) ahead_last = NULL;
        j->state = AHEAD_RUNNING;
        if (j->kind == AHEAD_COMPILE) --ahead_waiting;
        pthread_mutex_unlock(&ahead_lock);
        if (j->kind == AHEAD_STORE) {
            if (j->ok) cache_store(j->key, DEVICE_COMPILER ".bin", NULL, 0, j->code, j->code_size);
            else {
                /* The compiler's messages, as d3dx would return them; the next run reads the same answer. */
                char head[32];
                int size = snprintf(head, sizeof head, "hr=%08X\n", (unsigned)E_FAIL_);
                cache_store(j->key, DEVICE_COMPILER ".err", head, (size_t)size, j->messages, strlen(j->messages));
            }
            ahead_job_free(j);
            pthread_mutex_lock(&ahead_lock);
            continue;
        }
        ahead_compile(j);
        pthread_mutex_lock(&ahead_lock);
        j->state = AHEAD_DONE;
        pthread_cond_broadcast(&ahead_done);
    }
    return NULL;
}

static int ahead_start(void)
{
    if (ahead_threads) return ahead_threads > 0;
    long cpus = sysconf(_SC_NPROCESSORS_CONF), wanted = cpus - 2 < 2 ? 2 : cpus - 2 > 6 ? 6 : cpus - 2;
    const char *value = getenv("UT3_SHADER_THREADS");
    if (value && atoi(value) > 0 && atoi(value) <= 16) wanted = atoi(value);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 8u << 20);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int made = 0;
    for (long i = 0; i < wanted; ++i) {
        pthread_t thread;
        if (!pthread_create(&thread, &attr, ahead_thread, NULL)) ++made;
    }
    pthread_attr_destroy(&attr);
    ahead_threads = made ? made : -1;
    void_log("[d3dx] %d shader compiler threads", made);
    return made > 0;
}

/* With ahead_lock held. A wanted job goes first, the guesses behind it. */
static void ahead_push(ahead_job *j, int front)
{
    j->state = AHEAD_QUEUED;
    j->next_queued = NULL;
    if (front) { j->next_queued = ahead_first; ahead_first = j; if (!ahead_last) ahead_last = j; }
    else if (ahead_last) { ahead_last->next_queued = j; ahead_last = j; }
    else ahead_first = ahead_last = j;
    if (j->kind == AHEAD_COMPILE) ++ahead_waiting;
    pthread_cond_signal(&ahead_work);
}
static void ahead_unqueue(ahead_job *j)
{
    ahead_job *previous = NULL;
    for (ahead_job *q = ahead_first; q; previous = q, q = q->next_queued) {
        if (q != j) continue;
        if (previous) previous->next_queued = j->next_queued; else ahead_first = j->next_queued;
        if (ahead_last == j) ahead_last = previous;
        if (j->kind == AHEAD_COMPILE) --ahead_waiting;
        return;
    }
}
static void ahead_forget(ahead_job *j)
{
    for (ahead_job **p = &ahead_jobs; *p; p = &(*p)->next)
        if (*p == j) { *p = j->next; return; }
}

/* Macros the material sets (FMaterialShaderMap compile, 00F7B780): they lead the list. */
static int ahead_material_macro(const char *line)
{
    return !strncmp(line, "MATERIAL", 8) || !strncmp(line, "WORLD_COORDS=", 13);
}
static void ahead_split_macros(const char *macros, char *material, char *rest)
{
    const char *at = macros;
    while (*at && ahead_material_macro(at)) {
        const char *end = strchr(at, '\n');
        at = end ? end + 1 : at + strlen(at);
    }
    memcpy(material, macros, (size_t)(at - macros));
    material[at - macros] = 0;
    strcpy(rest, at);
}

static ahead_job *ahead_job_from(const ahead_template *t, const char *material_macros, ahead_text *material)
{
    ahead_job *j = (ahead_job *)calloc(1, sizeof *j);
    if (!j) return NULL;
    j->source = ahead_ref(t->source);
    for (int i = 0; i < t->include_count; ++i) j->include[i] = ahead_ref(i == t->material_index ? material : t->include[i]);
    j->include_count = t->include_count;
    j->function = strdup(t->function);
    j->profile = strdup(t->profile);
    j->flags = t->flags;
    size_t a = strlen(material_macros), b = strlen(t->macros);
    if ((j->macros = (char *)malloc(a + b + 1))) { memcpy(j->macros, material_macros, a); memcpy(j->macros + a, t->macros, b + 1); }
    if (!j->function || !j->profile || !j->macros) { ahead_job_free(j); return NULL; }
    return j;
}

static int ahead_group_find(uint64_t material_class, uint64_t factory, int any_class)
{
    int best = -1;
    for (int i = 0; i < ahead_group_count; ++i) {
        if (ahead_groups[i].factory != factory) continue;
        if (ahead_groups[i].material_class == material_class) return i;
        if (any_class && (best < 0 || ahead_groups[i].count > ahead_groups[best].count)) best = i;
    }
    return best;
}

static void ahead_guess_group(int group, uint64_t material_id, const char *material_macros, ahead_text *material)
{
    if (group < 0) return;
    const ahead_group *g = &ahead_groups[group];
    for (int i = 0; i < ahead_started_count; ++i) if (ahead_started_groups[i] == g->factory) return;
    if (ahead_started_count == 64) return;
    ahead_started_groups[ahead_started_count++] = g->factory;
    for (int i = 0; i < g->count; ++i) {
        ahead_job *j = ahead_job_from(&g->item[i], material_macros, material);
        if (!j) continue;
        j->key = ahead_key(j);
        j->material = material_id;
        pthread_mutex_lock(&ahead_lock);
        int known = 0;
        for (ahead_job *q = ahead_jobs; q && !known; q = q->next) known = q->key == j->key;
        if (!known) { j->next = ahead_jobs; ahead_jobs = j; ahead_push(j, 0); ++ahead_guesses; }
        pthread_mutex_unlock(&ahead_lock);
        if (known) ahead_job_free(j);
    }
}

/* The game asks for `wanted` (key set, not queued): learn from it and guess what follows. */
static void ahead_learn(const ahead_job *wanted)
{
    int at = -1;
    uint64_t factory = 1, identity = fnv(0xCBF29CE484222325ull, wanted->source->data, wanted->source->size);
    for (int i = 0; i < wanted->include_count; ++i) {
        if (!strcasecmp(wanted->include[i]->name, "Material.usf")) { at = i; continue; }
        if (!strcasecmp(wanted->include[i]->name, "VertexFactory.usf")) factory = wanted->include[i]->hash;
        identity = fnv(identity, &wanted->include[i]->hash, 8);
    }
    if (at < 0) return;                    /* not a material's shader */
    size_t size = strlen(wanted->macros) + 1;
    char *mine = (char *)malloc(2 * size), *rest = mine + size;
    if (!mine) return;
    ahead_split_macros(wanted->macros, mine, rest);
    identity = fnv(identity, rest, strlen(rest));
    identity = fnv(identity, wanted->function, strlen(wanted->function) + 1);
    identity = fnv(identity, wanted->profile, strlen(wanted->profile) + 1);
    identity = fnv(identity, &wanted->flags, 4);
    uint64_t material_class = fnv(0xCBF29CE484222325ull, mine, strlen(mine));
    uint64_t material_id = material_class ^ wanted->include[at]->hash;
    if (material_id != ahead_material) {
        /* Guesses of the previous material nobody asked for: drop what has not begun or is done. */
        pthread_mutex_lock(&ahead_lock);
        for (ahead_job **p = &ahead_jobs; *p;) {
            ahead_job *j = *p;
            if (j->state == AHEAD_RUNNING || j->material == material_id) { p = &j->next; continue; }
            if (j->state == AHEAD_QUEUED) ahead_unqueue(j);
            *p = j->next;
            ahead_job_free(j);
        }
        pthread_mutex_unlock(&ahead_lock);
        ahead_material = material_id;
        ahead_started_count = 0;
        ahead_current = -1;
    }
    int group = ahead_group_find(material_class, factory, 1);
    ahead_guess_group(group, material_id, mine, wanted->include[at]);
    /* Learn under this exact class. */
    int own = ahead_group_find(material_class, factory, 0);
    if (own < 0 && ahead_group_count < 1024) {
        ahead_group *grown = (ahead_group *)realloc(ahead_groups, (size_t)(ahead_group_count + 1) * sizeof *grown);
        if (grown) {
            ahead_groups = grown;
            own = ahead_group_count++;
            ahead_groups[own] = (ahead_group){ .material_class = material_class, .factory = factory, .next = -1 };
        }
    }
    if (own >= 0) {
        ahead_group *g = &ahead_groups[own];
        int known = 0;
        for (int i = 0; i < g->count && !known; ++i) known = g->item[i].identity == identity;
        if (!known && g->count < 512) {
            if (g->count == g->capacity) {
                int capacity = g->capacity ? 2 * g->capacity : 16;
                ahead_template *grown = (ahead_template *)realloc(g->item, (size_t)capacity * sizeof *grown);
                if (grown) { g->item = grown; g->capacity = capacity; }
            }
            if (g->count < g->capacity) {
                ahead_template *t = &g->item[g->count];
                memset(t, 0, sizeof *t);
                t->source = ahead_ref(wanted->source);
                t->include_count = wanted->include_count;
                t->material_index = at;
                for (int i = 0; i < t->include_count; ++i) if (i != at) t->include[i] = ahead_ref(wanted->include[i]);
                t->function = strdup(wanted->function);
                t->profile = strdup(wanted->profile);
                t->macros = strdup(rest);
                t->flags = wanted->flags;
                t->identity = identity;
                if (t->function && t->profile && t->macros) ++g->count;
            }
        }
        if (ahead_current >= 0 && ahead_current != own && ahead_groups[ahead_current].material_class == material_class)
            ahead_groups[ahead_current].next = own;
        ahead_current = own;
        /* The pool is running dry: start the vertex factory that followed this one last time. */
        pthread_mutex_lock(&ahead_lock);
        int waiting = ahead_waiting;
        pthread_mutex_unlock(&ahead_lock);
        if (waiting < ahead_threads) ahead_guess_group(g->next, material_id, mine, wanted->include[at]);
    }
    free(mine);
}

/* Compile what the game asks for, or take the pool's answer. The machine is released while the
 * game's thread waits; between the waits the loading movie and the connection get their turn. */
static ahead_job *ahead_answer(ahead_job *wanted)
{
    if (!ahead_start()) {
        void_blocking_begin();
        ahead_compile(wanted);
        void_blocking_end();
        return wanted;
    }
    ahead_learn(wanted);
    pthread_mutex_lock(&ahead_lock);
    ahead_job *j = ahead_jobs;
    while (j && j->key != wanted->key) j = j->next;
    if (j) {
        ++ahead_hits;
        ahead_job_free(wanted);
        if (j->state == AHEAD_QUEUED) { ahead_unqueue(j); ahead_push(j, 1); }
    } else {
        ++ahead_misses;
        j = wanted;
        j->material = ahead_material;
        j->next = ahead_jobs;
        ahead_jobs = j;
        ahead_push(j, 1);
    }
    while (j->state != AHEAD_DONE) {
        struct timespec until;
        clock_gettime(CLOCK_REALTIME, &until);
        until.tv_nsec += 20000000;
        if (until.tv_nsec >= 1000000000) { until.tv_nsec -= 1000000000; ++until.tv_sec; }
        pthread_mutex_unlock(&ahead_lock);
        void_blocking_begin();
        pthread_mutex_lock(&ahead_lock);
        while (j->state != AHEAD_DONE && pthread_cond_timedwait(&ahead_done, &ahead_lock, &until) != ETIMEDOUT) { }
        pthread_mutex_unlock(&ahead_lock);
        void_blocking_end();
        if (void_loading_service) void_loading_service();
        pthread_mutex_lock(&ahead_lock);
    }
    ahead_forget(j);
    pthread_mutex_unlock(&ahead_lock);
    return j;
}

/* The answer the game got goes to the cache on a thread of the pool (shared storage is slow). */
static void ahead_store(ahead_job *j)
{
    j->kind = AHEAD_STORE;
    if (ahead_threads > 0) {
        pthread_mutex_lock(&ahead_lock);
        ahead_push(j, 0);
        pthread_mutex_unlock(&ahead_lock);
        return;
    }
    if (j->ok) cache_store(j->key, DEVICE_COMPILER ".bin", NULL, 0, j->code, j->code_size);
    ahead_job_free(j);
}
