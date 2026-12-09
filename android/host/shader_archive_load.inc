#include "native_mode.inc"
#include <sys/mman.h>
#include <zlib.h>
#include "rhi_shader.inc"

/* Shared accounting only: callers still own the existing archive maps and
 * decompressed records. No second index or shader-payload cache. */
extern int rhi_trace_enabled;
static void rhi_shader_archive_event(int hit)
{
    if (__builtin_expect(rhi_trace_enabled, 0))
        rhi_shader_count(hit ? RHI_SHADER_ARCHIVE_HITS : RHI_SHADER_ARCHIVE_MISSES);
}

static const char archive_profile[] = "ut3-glsl-archive";
typedef struct {
    const shader_archive_header *header;
    const shader_archive_entry *index;
    int tried;
} shader_archive_map;
static shader_archive_map glsl_archive;

#ifdef __ANDROID__
extern int void_android_open_asset_fd(const char *name, int64_t *offset, int64_t *length) __attribute__((weak));
#endif

static int map_shader_archive(shader_archive_map *archive, int fd, int64_t offset, int64_t length,
                              const char *filename, const char *magic, const char *prefix)
{
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) goto unavailable;
    if (length < 0 && offset == 0) length = st.st_size;
    if (offset < 0 || offset > st.st_size || offset % _Alignof(shader_archive_entry) ||
        length < (int64_t)sizeof(shader_archive_header) || length > UINT32_MAX || length > st.st_size - offset)
        goto unavailable;
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0) goto unavailable;
    size_t displacement = (size_t)(offset % page);
    if ((uint64_t)length > SIZE_MAX - displacement) goto unavailable;
    size_t size = (size_t)length, mapped_bytes = size + displacement;
    void *mapping = mmap(NULL, mapped_bytes, PROT_READ, MAP_PRIVATE, fd, (off_t)(offset - (int64_t)displacement));
    if (mapping == MAP_FAILED) goto unavailable;
    const shader_archive_header *header = (const shader_archive_header *)((const uint8_t *)mapping + displacement);
    uint64_t end_index = sizeof *header + sizeof(shader_archive_entry) * (uint64_t)header->count;
    if (memcmp(header->magic, magic, sizeof header->magic) ||
        header->flags > UT3_ARCHIVE_DEFLATE || !header->count || end_index > size) goto bad;
    const shader_archive_entry *entries = (const shader_archive_entry *)(header + 1);
    size_t min_bytes = header->flags ? sizeof(uint32_t) + 1 : sizeof(shader_archive_record);
    for (uint32_t i = 0; i < header->count; ++i) {
        const shader_archive_entry *item = &entries[i];
        if (item->offset < end_index || (item->offset & 3) ||
            item->bytes < min_bytes || (uint64_t)item->offset + item->bytes > size ||
            (i && shader_archive_compare(item - 1, item) >= 0)) goto bad;
    }
    archive->header = header;
    archive->index = entries;
    void_log("[shaders] mapped %u PC-translated entries from %s%s (%zu bytes%s)", header->count, prefix, filename, size,
             header->flags ? ", compressed records" : "");
    return 1;
bad:
    void_log("[shaders] rejected invalid archive %s%s", prefix, filename);
    munmap(mapping, mapped_bytes);
    return 0;
unavailable:
    void_log("[shaders] cannot map %s%s", prefix, filename);
    return 0;
}

static void open_shader_archive(shader_archive_map *archive, const char *filename, const char *magic)
{
    if (archive->tried) return;
    archive->tried = 1;
    if (!void_native_mode(1)) return;
    char path[1100];
    if (snprintf(path, sizeof path, "%s/%s", void_data_dir(), filename) < (int)sizeof path) {
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            int loaded = map_shader_archive(archive, fd, 0, -1, filename, magic, "");
            close(fd);
            if (loaded) return;
        }
    }
#ifdef __ANDROID__
    if (void_android_open_asset_fd) {
        int64_t offset, length;
        int fd = void_android_open_asset_fd(filename, &offset, &length);
        if (fd >= 0) {
            map_shader_archive(archive, fd, offset, length, filename, magic, "APK assets/");
            close(fd);
        }
    }
#endif
}

/* One zlib stream into a buffer of exactly the recorded size, with all of the input consumed: what
 * uncompress2 checks, which the system libz exports only from Android 9 (API 28). */
static int shader_inflate(uint8_t *out, uint32_t out_bytes, const uint8_t *in, uint32_t in_bytes)
{
    z_stream stream = {.next_in = (Bytef *)in, .avail_in = in_bytes, .next_out = out, .avail_out = out_bytes};
    if (inflateInit(&stream) != Z_OK) return 0;
    int result = inflate(&stream, Z_FINISH);
    int complete = result == Z_STREAM_END && !stream.avail_in && !stream.avail_out;
    inflateEnd(&stream);
    return complete;
}

static const shader_archive_record *shader_record(const shader_archive_map *archive,
                                                   const d3d_shader *s, uint32_t variant, void **storage)
{
    *storage = NULL;
    if (!archive->header) return NULL;
    shader_archive_entry key = {shader_code_hash(s->bytecode, s->size), s->size, variant, 0, 0};
    const shader_archive_entry *item = bsearch(&key, archive->index, archive->header->count, sizeof *item, shader_archive_compare);
    if (!item) return NULL;
    const uint8_t *data = (const uint8_t *)archive->header + item->offset;
    uint32_t record_bytes = item->bytes;
    void *decoded = NULL;
    if (archive->header->flags == UT3_ARCHIVE_DEFLATE) {
        memcpy(&record_bytes, data, sizeof record_bytes);
        const size_t limit = 2u * 1024u * 1024u + sizeof(shader_archive_record) +
            256u * sizeof(shader_archive_uniform) + 1024u * sizeof(shader_archive_constant) +
            48u * sizeof(shader_archive_binding);
        if (record_bytes < sizeof(shader_archive_record) || record_bytes > limit) return NULL;
        decoded = malloc(record_bytes);
        if (!decoded) return NULL;
        if (!shader_inflate(decoded, record_bytes, data + sizeof record_bytes,
                            item->bytes - (uint32_t)sizeof record_bytes)) goto bad;
        data = decoded;
    }
    const shader_archive_record *r = (const shader_archive_record *)data;
    if (r->uniform_count > 256 || r->constant_count > 1024 || r->sampler_count > 16 || r->attribute_count > 32 ||
        r->output_bytes < 16 || r->output_bytes > 2 * 1024 * 1024 || r->instructions > INT32_MAX) goto bad;
    size_t bytes = sizeof *r + r->uniform_count * sizeof(shader_archive_uniform) +
        r->constant_count * sizeof(shader_archive_constant) +
        (r->sampler_count + r->attribute_count) * sizeof(shader_archive_binding);
    if (bytes + r->output_bytes != record_bytes) goto bad;
    *storage = decoded;
    return r;
bad:
    free(decoded);
    return NULL;
}

static const char *archive_payload(const shader_archive_record *r)
{
    const shader_archive_uniform *u = (const shader_archive_uniform *)(r + 1);
    const shader_archive_constant *c = (const shader_archive_constant *)(u + r->uniform_count);
    const shader_archive_binding *b = (const shader_archive_binding *)(c + r->constant_count);
    return (const char *)(b + r->sampler_count + r->attribute_count);
}

static const shader_archive_record *find_glsl(const d3d_shader *s, uint32_t variant, void **storage)
{
    extern int d3d_gl_probe_no_archive(void);
    if (d3d_gl_probe_no_archive()) { *storage = NULL; return NULL; }
    open_shader_archive(&glsl_archive, "stock-shaders.utsl", UT3_GLSL_ARCHIVE);
    const shader_archive_record *r = shader_record(&glsl_archive, s, variant, storage);
    if (!r) return NULL;
    const char *source = archive_payload(r);
    if (memcmp(source, "#version 310 es", 15) || memchr(source, '\0', r->output_bytes) != source + r->output_bytes - 1) {
        free(*storage);
        *storage = NULL;
        return NULL;
    }
    return r;
}

typedef struct {
    MOJOSHADER_parseData parse;
    void *storage;
} shader_archive_parse;

static void archive_metadata_free(const MOJOSHADER_parseData *parse)
{
    const shader_archive_parse *archive = (const shader_archive_parse *)parse;
    free(archive->storage);
    free((void *)archive);
}

static MOJOSHADER_parseData *archive_metadata(const shader_archive_record *r, int pixel, void *storage)
{
    const shader_archive_uniform *u = (const shader_archive_uniform *)(r + 1);
    const shader_archive_constant *c = (const shader_archive_constant *)(u + r->uniform_count);
    const shader_archive_binding *b = (const shader_archive_binding *)(c + r->constant_count);
    for (uint32_t i = 0; i < r->uniform_count; ++i) {
        uint32_t limit = u[i].type == MOJOSHADER_UNIFORM_FLOAT ? (pixel ? 224u : 256u) : 16u;
        if (!memchr(u[i].name, '\0', sizeof u[i].name) || u[i].type > MOJOSHADER_UNIFORM_BOOL ||
            u[i].index >= limit || u[i].count > limit - u[i].index ||
            (u[i].literal && (u[i].type != MOJOSHADER_UNIFORM_FLOAT || !u[i].count || !u[i].name[0]))) return NULL;
    }
    for (uint32_t i = 0; i < r->constant_count; ++i)
        if (c[i].type > MOJOSHADER_UNIFORM_BOOL || c[i].index > INT32_MAX) return NULL;
    for (uint32_t i = 0; i < r->sampler_count + r->attribute_count; ++i) {
        if (!b[i].name[0] || !memchr(b[i].name, '\0', sizeof b[i].name) || b[i].index >= 16) return NULL;
        if (i < r->sampler_count) {
            if (b[i].type > MOJOSHADER_SAMPLER_VOLUME || (!pixel && b[i].index >= 4)) return NULL;
        } else if (b[i].type >= MOJOSHADER_USAGE_TOTAL &&
                   /* vFace and vPos of a pixel shader have no usage (MOJOSHADER_USAGE_UNKNOWN, stored as
                    * 0xFFFFFFFF). Refusing them sent every two-sided material's shader to the translator on
                    * the device although its record is in the archive (24 November 2026). */
                   !(pixel && b[i].type == (uint32_t)MOJOSHADER_USAGE_UNKNOWN)) return NULL;
    }
    shader_archive_parse *archive = calloc(1, sizeof *archive + r->uniform_count * sizeof(MOJOSHADER_uniform) +
        r->sampler_count * sizeof(MOJOSHADER_sampler) + r->attribute_count * sizeof(MOJOSHADER_attribute) +
        r->constant_count * sizeof(MOJOSHADER_constant));
    if (!archive) return NULL;
    archive->storage = storage;
    MOJOSHADER_parseData *p = &archive->parse;
    MOJOSHADER_uniform *uniforms = (MOJOSHADER_uniform *)(archive + 1);
    MOJOSHADER_sampler *samplers = (MOJOSHADER_sampler *)(uniforms + r->uniform_count);
    MOJOSHADER_attribute *attributes = (MOJOSHADER_attribute *)(samplers + r->sampler_count);
    MOJOSHADER_constant *constants = (MOJOSHADER_constant *)(attributes + r->attribute_count);
    for (uint32_t i = 0; i < r->uniform_count; ++i)
        uniforms[i] = (MOJOSHADER_uniform){u[i].type, u[i].index, u[i].count, !!u[i].literal, u[i].name};
    for (uint32_t i = 0; i < r->constant_count; ++i) {
        constants[i].type = c[i].type;
        constants[i].index = (int)c[i].index;
        memcpy(&constants[i].value, c[i].value, sizeof c[i].value);
    }
    for (uint32_t i = 0; i < r->sampler_count; ++i)
        samplers[i] = (MOJOSHADER_sampler){b[i].type, b[i].index, b[i].name, 0};
    b += r->sampler_count;
    for (uint32_t i = 0; i < r->attribute_count; ++i)
        attributes[i] = (MOJOSHADER_attribute){b[i].type, b[i].index, b[i].name};
    p->shader_type = pixel ? MOJOSHADER_TYPE_PIXEL : MOJOSHADER_TYPE_VERTEX;
    p->major_ver = 3;
    p->instruction_count = (int)r->instructions;
    p->output = archive_payload(r);
    p->output_len = (int)r->output_bytes;
    p->uniforms = uniforms; p->uniform_count = (int)r->uniform_count;
    p->constants = constants; p->constant_count = (int)r->constant_count;
    p->samplers = samplers; p->sampler_count = (int)r->sampler_count;
    p->attributes = attributes; p->attribute_count = (int)r->attribute_count;
    return p;
}

static const MOJOSHADER_parseData *archive_shader_probe(const d3d_shader *s)
{
    void *storage;
    const shader_archive_record *r = find_glsl(s, 0, &storage);
    MOJOSHADER_parseData *p = r ? archive_metadata(r, s->pixel, storage) : NULL;
    if (p) {
        p->profile = archive_profile;
        --p->output_len;
    } else free(storage);
    return p;
}

static const MOJOSHADER_parseData *archive_shader(const d3d_shader *s)
{
    const MOJOSHADER_parseData *p = archive_shader_probe(s);
    rhi_shader_archive_event(p != NULL);
    return p;
}
