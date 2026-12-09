/* Windows and Android ARM64 store these fields as little-endian integers. */
#define UT3_GLSL_ARCHIVE "UT3GLSL1"
#define UT3_SPIRV_ARCHIVE "UT3SPRV3"
#define UT3_ARCHIVE_DEFLATE 1u
#define UT3_ARCHIVE_NAME 48

typedef struct {
    char magic[8];
    uint32_t count, flags;
} shader_archive_header;

typedef struct {
    uint64_t hash;
    uint32_t shader_bytes, variant, offset, bytes;
} shader_archive_entry;

typedef struct {
    uint32_t output_bytes, uniform_count, constant_count, sampler_count, attribute_count, instructions;
} shader_archive_record;

typedef struct {
    uint32_t type, index, count, literal;
    char name[UT3_ARCHIVE_NAME];
} shader_archive_uniform;

typedef struct {
    uint32_t type, index, value[4];
} shader_archive_constant;

typedef struct {
    uint32_t type, index;
    char name[UT3_ARCHIVE_NAME];
} shader_archive_binding;

_Static_assert(sizeof(shader_archive_header) == 16 && sizeof(shader_archive_entry) == 24, "shader archive header layout");
_Static_assert(sizeof(shader_archive_record) == 24 && sizeof(shader_archive_uniform) == 64 &&
               sizeof(shader_archive_constant) == 24 && sizeof(shader_archive_binding) == 56, "shader archive record layout");

static uint64_t shader_code_hash(const uint8_t *code, uint32_t size)
{
    uint64_t hash = 1469598103934665603ull;
    for (uint32_t i = 0; i < size; ++i) hash = (hash ^ code[i]) * 1099511628211ull;
    return hash;
}

static int shader_archive_compare(const void *left, const void *right)
{
    const shader_archive_entry *a = left, *b = right;
    if (a->hash != b->hash) return a->hash < b->hash ? -1 : 1;
    if (a->shader_bytes != b->shader_bytes) return a->shader_bytes < b->shader_bytes ? -1 : 1;
    return a->variant < b->variant ? -1 : a->variant > b->variant;
}
