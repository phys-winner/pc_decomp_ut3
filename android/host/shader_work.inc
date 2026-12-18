/* What a load still has to compile (included by d3dx9.c).
 *
 * UE3 compiles a material's shaders in its PostLoad when no shader cache gave it a complete shader
 * map. While the game's thread stands in the first compile, all materials of the load are already
 * read, so the same questions the engine will ask can be asked for each of them now: is there a
 * map for its id (FMaterialShaderMap::FindId 00F78C90), is the map complete (IsComplete 00F79EF0),
 * and which shader types does it want for which vertex factory (the ShouldCache calls of
 * FMeshMaterialShaderMap::IsComplete 0114FCC0). These functions only read. */
#define WORK_FIND_MAP_VA 0x00F78C90u       /* cdecl (FStaticParameterSet *, platform) */
#define WORK_IS_COMPLETE_VA 0x00F79EF0u    /* thiscall (FMaterial *) */
#define WORK_SHADER_TYPES 0x01DECC84u      /* lists of { type, next } */
#define WORK_FACTORY_TYPES 0x01DED6C8u
#define WORK_PLATFORM 0x01DECB50u          /* GRHIShaderPlatform */
#define WORK_OBJECTS 0x01DE5FA4u           /* GObjObjects: data, count */
#define OBJECT_FLAGS_HIGH 12u
#define NEED_POST_LOAD 0x01000000u         /* ConditionalPostLoad 00B8F180 */
#define MATERIAL_RESOURCE 0x1F8u
#define INSTANCE_PARENT 0x4Cu
#define INSTANCE_FLAGS 0x50u               /* bit 0: has a static permutation */
#define INSTANCE_PARAMETERS 0x54u
#define INSTANCE_RESOURCE 0x5Cu
#define MATERIAL_FLAGS 0x1F0u              /* 0x20000: made for Shader Model 2 only (CacheResourceShaders) */
#define MATERIAL_SM2_ONLY 0x20000u
#define RESOURCE_MAP 0x28u                 /* its shader map; a compile fills it and registers it at the end */
#define SET_SWITCHES 0x14u                 /* FStaticParameterSet: base id, then two arrays (00F786A0) */
#define SET_MASKS 0x20u
#define RESOURCE_ID 0x2Cu
#define RESOURCE_BYTES 0xC0u               /* FMaterial ends near 0x90, the material follows */
enum { WORK_TYPES = 1024, WORK_FACTORIES = 64, WORK_ITEMS = 8192, WORK_SETS = 2048 };

extern int void_object_is_a(uint32_t object, const char *class_name) __attribute__((weak));
typedef struct { uint32_t object, cost, seen; uint8_t waiting, needed; } work_item;
static work_item work_items[WORK_ITEMS];
static uint32_t work_types[2][WORK_TYPES], work_factories[WORK_FACTORIES];   /* [1]: per vertex factory */
static int work_type_count[2], work_factory_count, work_state;               /* 0 new, 1 ready, -1 not this game */
static uint32_t work_item_count, work_scan_number, work_needed, work_expected;
static uint64_t work_sets[WORK_SETS];                                        /* static parameter sets counted */
static uint32_t work_set_count;
static uint8_t work_known[WORK_FACTORIES + 1][WORK_TYPES / 8];               /* already asked for once */

static uint32_t work_list(uint32_t head, uint32_t *out, uint32_t limit, uint32_t size)
{
    uint32_t n = 0;
    if (!void_vm_readable(head, 4)) return 0;
    for (uint32_t node = MEM32(head); node; node = MEM32(node + 4)) {
        if (n == limit || !void_vm_readable(node, 8) || !void_vm_readable(MEM32(node), size)) return 0;
        out[n++] = MEM32(node);
    }
    return n;
}

static int work_ready(void)
{
    static const uint8_t find_map[] = { 0x8B,0x44,0x24,0x04,0x50,0x8B,0x44,0x24,0x0C,0x8D,0x0C,0xC5 };
    static const uint8_t is_complete[] = { 0x83,0xEC,0x08,0x53,0x55,0x56,0x57,0x8B,0xF9,0xC7,0x44,0x24,0x10,0x01 };
    static uint32_t all[2 * WORK_TYPES];
    if (work_state) return work_state > 0;
    work_state = -1;
    if (!void_object_is_a || !void_vm_readable(WORK_FIND_MAP_VA, sizeof find_map) ||
        !void_vm_readable(WORK_IS_COMPLETE_VA, sizeof is_complete) ||
        memcmp(GPTR(WORK_FIND_MAP_VA), find_map, sizeof find_map) ||
        memcmp(GPTR(WORK_IS_COMPLETE_VA), is_complete, sizeof is_complete)) return 0;
    uint32_t n = work_list(WORK_SHADER_TYPES, all, 2 * WORK_TYPES, 0x5C);
    for (uint32_t i = 0; i < n; ++i)
        for (int mesh = 0; mesh < 2; ++mesh) {               /* GetMaterialShaderType, GetMeshMaterialShaderType */
            uint32_t type = void_call_guest_this(MEM32(MEM32(all[i]) + (mesh ? 12u : 8u)), all[i], 0, NULL);
            if (type && work_type_count[mesh] < WORK_TYPES) work_types[mesh][work_type_count[mesh]++] = type;
        }
    n = work_list(WORK_FACTORY_TYPES, work_factories, WORK_FACTORIES, 0x24);
    for (uint32_t i = 0; i < n; ++i)
        if (MEM8(work_factories[i] + 0x18) & 1) work_factories[work_factory_count++] = work_factories[i];
    if (work_type_count[1] && work_factory_count) work_state = 1;
    void_log("[d3dx] %d material and %d mesh shader types, %d vertex factories", work_type_count[0], work_type_count[1],
        work_factory_count);
    return work_state > 0;
}

/* The first request of a shader type for a vertex factory cannot be guessed (shader_ahead.inc): the
 * game waits for it alone, while the pool answers as many guessed ones as it has threads. */
static uint32_t work_shader_cost(int factory, int type)
{
    uint8_t *known = &work_known[factory][type >> 3], bit = (uint8_t)(1u << (type & 7));
    ++work_expected;
    if (*known & bit) return 1;
    *known |= bit;
    return ahead_threads > 0 ? (uint32_t)ahead_threads : 1;
}

static uint32_t work_material_cost(uint32_t resource, uint32_t platform)
{
    uint32_t wants = MEM32(MEM32(resource) + 12), cost = 0;  /* FMaterial::ShouldCache(platform, type, factory) */
    for (int i = 0; i < work_type_count[0]; ++i) {
        uint32_t type = work_types[0][i], args[3] = { platform, resource }, mine[3] = { platform, type, 0 };
        if (void_call_guest(MEM32(type + 0x58), 2, args, 0) && void_call_guest_this(wants, resource, 3, mine))
            cost += work_shader_cost(WORK_FACTORIES, i);
    }
    for (int i = 0; i < work_type_count[1]; ++i)
        for (int f = 0; f < work_factory_count; ++f) {
            uint32_t type = work_types[1][i], factory = work_factories[f];
            uint32_t args[3] = { platform, resource, factory }, mine[3] = { platform, type, factory };
            uint32_t theirs[3] = { platform, resource, type };
            if (void_call_guest(MEM32(type + 0x58), 3, args, 0) && void_call_guest_this(wants, resource, 3, mine) &&
                void_call_guest(MEM32(factory + 0x20), 3, theirs, 0)) cost += work_shader_cost(f, i);
        }
    return cost;
}

/* A resource knows its material: without that its virtual functions must not be called. */
static int work_resource(uint32_t resource, uint32_t material)
{
    if (!resource || !void_vm_readable(resource, RESOURCE_BYTES) || !void_vm_readable(MEM32(resource), 16)) return 0;
    for (uint32_t i = 4; i < RESOURCE_BYTES; i += 4) if (MEM32(resource + i) == material) return 1;
    return 0;
}

/* Instances with equal static parameters share one shader map: only the first compiles it. The same
 * fields as the engine compares: a switch { name 8, value, override, id 16 }, a component mask
 * { name 8, r, g, b, a, override, id 16 }; the override mark is left out. Returns 1 for a repeated set. */
static int work_set_repeats(uint32_t set)
{
    uint64_t key = 0xCBF29CE484222325ull;
    key = fnv(key, GPTR(set), 16);
    for (int masks = 0; masks < 2; ++masks) {
        uint32_t array = set + (masks ? SET_MASKS : SET_SWITCHES) - 4u, data = MEM32(array), count = MEM32(array + 4);
        uint32_t size = masks ? 0x2Cu : 0x20u, values = size - 20u;
        key = fnv(key, &count, 4);
        if (count > 4096 || (count && !void_vm_readable(data, count * size))) return 0;
        for (uint32_t i = 0; i < count; ++i, data += size) {
            key = fnv(key, GPTR(data), values);
            key = fnv(key, GPTR(data + size - 16u), 16);
        }
    }
    for (uint32_t i = 0; i < work_set_count; ++i) if (work_sets[i] == key) return 1;
    if (work_set_count < WORK_SETS) work_sets[work_set_count++] = key;
    return 0;
}

/* The cost of a material without a complete shader map, 0 when the engine will compile nothing. */
static uint32_t work_cost(uint32_t object, int waiting)
{
    uint32_t platform = MEM32(WORK_PLATFORM), material = object, resource, parameters = 0, own;
    if (void_object_is_a(object, "Material")) {
        if (!void_vm_readable(object + MATERIAL_FLAGS, MATERIAL_RESOURCE + 4 - MATERIAL_FLAGS)) return 0;
        own = resource = MEM32(object + MATERIAL_RESOURCE);
    } else {
        if (!void_vm_readable(object, INSTANCE_RESOURCE + 4) || !(MEM32(object + INSTANCE_FLAGS) & 1)) return 0;
        parameters = MEM32(object + INSTANCE_PARAMETERS);
        own = MEM32(object + INSTANCE_RESOURCE);
        for (int depth = 0; material && !void_object_is_a(material, "Material"); ++depth) {
            if (depth == 16 || !void_vm_readable(material, INSTANCE_RESOURCE + 4) ||
                !void_object_is_a(material, "MaterialInstance")) return 0;
            material = MEM32(material + INSTANCE_PARENT);
        }
        if (!material || !parameters || !void_vm_readable(parameters, 40)) return 0;
        /* Without static parameters of its own its key is the material's, whose map it then finds. */
        if (!MEM32(parameters + SET_SWITCHES) && !MEM32(parameters + SET_MASKS)) return 0;
        resource = work_resource(own, material) ? own : MEM32(material + MATERIAL_RESOURCE);
    }
    if (!work_resource(resource, material)) return 0;
    if (MEM32(material + MATERIAL_FLAGS) & MATERIAL_SM2_ONLY) return 0;
    uint32_t stack = g_esp, args[2] = { parameters, platform };
    if (!parameters) {                                       /* a parameter set of the id alone, as in 00E1A010 */
        g_esp -= 64;
        args[0] = g_esp;
        memset(GPTR(args[0]), 0, 64);
        memcpy(GPTR(args[0]), GPTR(resource + RESOURCE_ID), 16);
    }
    uint32_t map = void_call_guest(WORK_FIND_MAP_VA, 2, args, 0);
    g_esp = stack;
    if (map && (!waiting || void_call_guest_this(WORK_IS_COMPLETE_VA, map, 1, &resource))) return 0;
    /* Unregistered: a complete one was replaced and compiles nothing, the other is compiled right now. */
    uint32_t held = map || waiting ? 0 : MEM32(resource + RESOURCE_MAP);
    if (held && void_vm_readable(held, 64) && void_call_guest_this(WORK_IS_COMPLETE_VA, held, 1, &resource)) return 0;
    if (parameters && work_set_repeats(parameters)) return 0;
    return work_material_cost(resource, platform);
}

static work_item *work_find(uint32_t object, int add)
{
    uint32_t at = (object >> 4) * 2654435761u >> 19;         /* 13 bits: WORK_ITEMS */
    for (;; at = (at + 1) % WORK_ITEMS) {
        if (work_items[at].object == object) return &work_items[at];
        if (!work_items[at].object) break;
    }
    if (!add || work_item_count >= WORK_ITEMS / 2) return NULL;
    ++work_item_count;
    work_items[at].object = object;
    return &work_items[at];
}

static void work_reset(void)
{
    memset(work_items, 0, sizeof work_items);
    work_set_count = work_item_count = work_scan_number = work_needed = work_expected = 0;
}

/* When the game turns to another material. The one it compiles now has left the waiting ones. */
static void work_scan(shader_progress *p)
{
    if (!work_ready() || !void_vm_readable(WORK_OBJECTS, 8)) return;
    uint32_t data = MEM32(WORK_OBJECTS), count = MEM32(WORK_OBJECTS + 4);
    if (!data || count > 4000000u || !void_vm_readable(data, count * 4u)) return;
    uint32_t eax = g_eax, ecx = g_ecx, edx = g_edx, waiting = 0, current = 0;
    uint64_t rest = 0, now = 0, started = void_perf_now_ns();
    int first = !work_scan_number++;
    /* The current one first: its requests are the ones that teach the pool. */
    for (int pass = first ? 0 : 1; pass < 2; ++pass)
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t object = MEM32(data + 4u * i);
            if (!object) continue;
            int waits = (MEM32(object + OBJECT_FLAGS_HIGH) & NEED_POST_LOAD) != 0;
            work_item *item = NULL;
            if (waits ? pass == 1 : pass == 0) {
                if (void_object_is_a(object, "Material") || void_object_is_a(object, "MaterialInstance"))
                    item = work_find(object, 1);
            } else if (pass == 1) item = work_find(object, 0);
            if (!item) continue;
            if (!item->seen) {
                item->cost = work_cost(object, waits);
                item->needed = item->cost != 0;
                item->waiting = item->needed;
                work_needed += item->needed;
            }
            item->seen = work_scan_number;
            if (!item->waiting) continue;
            if (waits) { rest += item->cost; ++waiting; }
            else { now += item->cost; current = 1; item->waiting = 0; }
        }
    g_eax = eax; g_ecx = ecx; g_edx = edx;
    progress_material(p, now, rest, work_needed - waiting - current, work_needed);
    if (first) void_log("[d3dx] this load has %u materials without shaders, about %u shaders to compile (cost %llu now, "
        "%llu later; counted in %.1f ms)", work_needed, work_expected, (unsigned long long)now, (unsigned long long)rest,
        (double)(void_perf_now_ns() - started) / 1e6);
}
