/* Name lookups under the userdata folder: kept in memory for a moment, exact after this host's own changes,
 * and following changes from outside within the listing's lifetime. A device program; takes the folder to work in.
 * Build: clang --target=aarch64-linux-android29 -O1 -Iandroid/host -Iandroid/runtime tests/test_data_listings.c
 *   -o listings -static -Wl,--unresolved-symbols=ignore-all   (the rest of the host is not called) */
#include "../android/host/files.c"
#include <assert.h>
#include <stdarg.h>

/* The guest registers of the shim entries, which the test does not call. */
uint32_t g_eax, g_esp;
int void_verbose;
void void_set_last_error(uint32_t error) { (void)error; }
/* A static executable on Bionic needs a 64-byte aligned TLS segment. */
__attribute__((aligned(64), used)) _Thread_local char tls_alignment[64];

static char data[1024];
static int leaf_of(const char *path, char *host_out)
{
    int parent = 0, leaf = -1;
    char *host = to_host_ex(path, RESOLVE_OVERLAY, &parent, &leaf, NULL);
    assert(host);
    if (host_out) snprintf(host_out, 2048, "%s", host);
    free(host);
    return parent ? leaf : -2;
}
static void touch(const char *name)
{
    char path[2048]; snprintf(path, sizeof path, "%s/%s", data, name);
    int fd = open(path, O_WRONLY | O_CREAT, 0664); assert(fd >= 0); close(fd);
}
static double seconds(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

int main(int argc, char **argv)
{
    assert(argc == 2);
    char game[1024], host[2048], path[2048];
    snprintf(game, sizeof game, "%s/game", argv[1]); snprintf(data, sizeof data, "%s/userdata", argv[1]);
    mkdirs(game); mkdirs(data);
    snprintf(path, sizeof path, "%s/Documents/My Games/UTGame/Config", data); mkdirs(path);
    /* void_files_init without the log and the ZIP mount. */
    snprintf(game_root, sizeof game_root, "%s", game); snprintf(data_root, sizeof data_root, "%s", data);
    add_mount("C:\\Users\\Player\\Documents", "%s/Documents", data); add_mount("C:\\Games\\UT3", "%s", game);
#define DIR_ "C:\\Users\\Player\\Documents\\My Games\\UTGame\\Config\\"
    touch("Documents/My Games/UTGame/Config/UTEngine.ini");
    assert(leaf_of(DIR_ "utengine.INI", host) == 1 && strstr(host, "/UTEngine.ini"));
    assert(leaf_of(DIR_ "missing.ini", host) == 0 && strstr(host, "/missing.ini"));
    assert(leaf_of(DIR_ "none\\missing.ini", NULL) == -2);
    /* The host's own change shows at once. */
    touch("Documents/My Games/UTGame/Config/Missing.ini");
    snprintf(path, sizeof path, "%s/Documents/My Games/UTGame/Config/Missing.ini", data);
    uint32_t generation = listing_generation;
    listing_forget_parent(path, 0);
    assert(listing_generation == generation);     /* installation misses stay valid */
    assert(leaf_of(DIR_ "missing.ini", host) == 1 && strstr(host, "/Missing.ini"));
    /* A change from outside shows after the listing's lifetime, also right after a scan. */
    for (int i = 0; i < 4; ++i) {
        char name[64], guest[256];
        snprintf(name, sizeof name, "Documents/My Games/UTGame/Config/Outside%d.ini", i);
        snprintf(guest, sizeof guest, DIR_ "outside%d.ini", i);
        assert(leaf_of(guest, NULL) == 0);
        touch(name);
        usleep((DATA_LISTING_MS + 50) * 1000);
        assert(leaf_of(guest, host) == 1);
        snprintf(path, sizeof path, "%s/%s", data, name); assert(!unlink(path));
        usleep((DATA_LISTING_MS + 50) * 1000);
        assert(leaf_of(guest, NULL) == 0);
    }
    /* From memory alone: known while the listings are fresh, unknown after that. */
    {
        int parent = 0, leaf = 1;
        usleep((DATA_LISTING_MS + 50) * 1000);
        assert(leaf_of(DIR_ "absent.ini", NULL) == 0);
        uint64_t scans = listing_loads, checks = listing_checks;
        char *known = to_host_ex(DIR_ "absent.ini", RESOLVE_OVERLAY | RESOLVE_CACHED_ONLY, &parent, &leaf, NULL);
        assert(known && parent && !leaf); free(known);
        known = to_host_ex(DIR_ "none\\absent.ini", RESOLVE_OVERLAY | RESOLVE_CACHED_ONLY, &parent, &leaf, NULL);
        assert(known && !parent && !leaf); free(known);
        usleep((DATA_LISTING_MS + 50) * 1000);
        assert(!to_host_ex(DIR_ "absent.ini", RESOLVE_OVERLAY | RESOLVE_CACHED_ONLY, &parent, &leaf, NULL));
        assert(scans == listing_loads && checks == listing_checks);
    }
    /* A folder that is there is not made again and leaves the listings alone. */
    {
        assert(leaf_of(DIR_ "absent.ini", NULL) == 0);
        uint64_t scans = listing_loads;
        assert(!create_directory("C:\\Users\\Player\\Documents\\My Games\\UTGame\\Config"));
        assert(create_directory(DIR_ "New") && leaf_of(DIR_ "new", host) == 1 && strstr(host, "/New"));
        assert(listing_loads <= scans + 1);
        snprintf(path, sizeof path, "%s/Documents/My Games/UTGame/Config/New", data); assert(!rmdir(path));
        listing_forget_parent(path, 0);
    }
    /* Sizes are never cached. */
    struct stat st; snprintf(path, sizeof path, "%s/Documents/My Games/UTGame/Config/UTEngine.ini", data);
    assert(!cached_stat(path, &st) && st.st_size == 0);
    int fd = open(path, O_WRONLY); assert(write(fd, "abc", 3) == 3); close(fd);
    assert(!cached_stat(path, &st) && st.st_size == 3);
    double t = seconds();
    for (int i = 0; i < 2000; ++i) assert(leaf_of(DIR_ "absent.ini", NULL) == 0);
    double cached = seconds() - t;
    data_root[0] = 0;                              /* the live lookups of before */
    t = seconds();
    for (int i = 0; i < 2000; ++i) assert(leaf_of(DIR_ "absent.ini", NULL) == 0);
    printf("data listings: PASS; 2000 missing names: %.3f s from memory, %.3f s live; %llu scans, %llu checks\n",
           cached, seconds() - t, (unsigned long long)listing_loads, (unsigned long long)listing_checks);
    return 0;
}
