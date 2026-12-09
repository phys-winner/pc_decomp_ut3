/* Shared types for the UP2 old/new producer harness. Not a production header. */
#ifndef UP2_FIXTURE_H
#define UP2_FIXTURE_H
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "rhi_commands.h"

typedef struct { uint64_t read_at; } d3d_buffer;
typedef struct { uint16_t stream, offset; uint8_t type, method, usage, usage_index; } d3d_vertex_element;
typedef struct { int count; d3d_vertex_element elements[16]; } d3d_decl;
typedef struct { uint32_t width, height; } d3d_surface;
typedef struct { uint32_t rtype, usage, width, height; } d3d_texture;
typedef struct {
    void *streams[16], *indices;
    uint32_t stream_freq[16], stream_stride[16], stream_offset[16];
    uint32_t rs[256], viewport[4];
    d3d_texture *textures[16];
    d3d_decl *decl;
} d3d_state;
typedef struct d3d_device {
    struct { uint32_t guest; } com;
    d3d_state st;
    d3d_surface *backbuffer, *rt[4];
    void *recording;
} d3d_device;

typedef struct {
    uint64_t records, bytes, syncs, sync_ns, frame_waits, frame_wait_ns;
    uint64_t ring_waits, ring_wait_ns, render_busy_ns;
} d3d_rt_stats_t;

/* Must match RhiUPQueueRecord in rhi_up.inc. The side TU static-asserts it. */
typedef struct {
    uint32_t record_bytes, postfx_choices;
    RhiUPRecord up;
} Up2QueueRecord;

#define UP2_MEM_SIZE (20u << 20)
extern uint8_t up2_mem[UP2_MEM_SIZE];
#define GPTR(a) (up2_mem + (uint32_t)(a))
extern uint32_t up2_bad_lo, up2_bad_hi;
int void_vm_readable(uint32_t address, uint32_t bytes);
#define BUF_RT(b) (b)
static d3d_device up2_mirror;
#define RDEV (&up2_mirror)

void d3d_rt_stats(d3d_rt_stats_t *out);
void d3d_rt_sync_state(d3d_device *device);
void *d3d_rt_begin(void (*fn)(void *), uint32_t size);
void d3d_rt_commit(void);
uint64_t d3d_rt_position(void);
void rhi_draw_count(uint32_t bytes, int compare, int mismatch);
void void_log(const char *format, ...);
void *void_com_host(uint32_t guest);
extern int rhi_trace_enabled;
extern int d3d_vk_active;

static inline uint64_t draw_hash_bytes(uint64_t hash, const void *data, size_t bytes)
{
    const uint8_t *p = data;
    for (size_t i = 0; i < bytes; ++i) hash = (hash ^ p[i]) * UINT64_C(1099511628211);
    return hash ? hash : 1;
}

extern int up2_side;
extern uint64_t up2_events[2][8];
void up2_begin_side(int side);
#endif
