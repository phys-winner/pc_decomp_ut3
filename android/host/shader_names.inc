/* The names in the shader cache, read once (included by d3dx9.c).
 *
 * A shader no cache holds used to cost eight failing opens on the game's thread (bytecode or error,
 * d3dx's or the device compiler's, for the compile and for the disassembly that follows it). On the
 * shared storage an open takes milliseconds, so a new map lost most of a minute to them. The set
 * answers instead. Files another program adds while the game runs are seen at the next start. */
#include <dirent.h>
#include <errno.h>
#include <pthread.h>

static pthread_mutex_t names_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t *names_slot;               /* open addressing, 0 is free */
static size_t names_count, names_capacity;
static int names_state;                    /* 0 not read, 1 complete, -1 unknown: try every open */

static uint64_t names_hash(const char *name)
{
    uint64_t h = 0xCBF29CE484222325ull;
    for (; *name; ++name) {
        unsigned char c = (unsigned char)*name;
        h = (h ^ (c >= 'A' && c <= 'Z' ? c + 32u : c)) * 0x100000001B3ull;
    }
    h ^= h >> 29;
    return h ? h : 1;
}
/* With names_lock held. */
static int names_put(uint64_t h)
{
    if (2 * (names_count + 1) > names_capacity) {
        size_t capacity = names_capacity ? 2 * names_capacity : 8192;
        uint64_t *grown = (uint64_t *)calloc(capacity, sizeof *grown);
        if (!grown) return 0;
        for (size_t i = 0; i < names_capacity; ++i) {
            if (!names_slot[i]) continue;
            size_t at = names_slot[i] & (capacity - 1);
            while (grown[at]) at = (at + 1) & (capacity - 1);
            grown[at] = names_slot[i];
        }
        free(names_slot);
        names_slot = grown;
        names_capacity = capacity;
    }
    size_t at = h & (names_capacity - 1);
    for (; names_slot[at]; at = (at + 1) & (names_capacity - 1)) if (names_slot[at] == h) return 1;
    names_slot[at] = h;
    ++names_count;
    return 1;
}
static void names_read(const char *dir)
{
    names_state = -1;
    DIR *d = opendir(dir);
    if (!d) { if (errno == ENOENT) names_state = 1; return; }
    errno = 0;
    for (struct dirent *e; (e = readdir(d));) if (!names_put(names_hash(e->d_name))) { closedir(d); return; }
    if (!errno) names_state = 1;
    closedir(d);
}

/* 0 only when the cache directory certainly has no such file. */
static int names_may_have(const char *dir, const char *name)
{
    pthread_mutex_lock(&names_lock);
    if (!names_state) names_read(dir);
    int found = names_state < 0;
    if (!found && names_capacity) {
        uint64_t h = names_hash(name);
        for (size_t at = h & (names_capacity - 1); names_slot[at] && !found; at = (at + 1) & (names_capacity - 1)) found = names_slot[at] == h;
    }
    pthread_mutex_unlock(&names_lock);
    return found;
}
/* A file this process has just written. Before the directory is read there is nothing to add to. */
static void names_add(const char *name)
{
    pthread_mutex_lock(&names_lock);
    if (names_state > 0 && !names_put(names_hash(name))) names_state = -1;
    pthread_mutex_unlock(&names_lock);
}
static void names_distrust(void)
{
    pthread_mutex_lock(&names_lock);
    names_state = -1;
    pthread_mutex_unlock(&names_lock);
}
