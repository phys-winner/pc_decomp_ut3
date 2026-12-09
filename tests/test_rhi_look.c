#include "rhi_context.h"
#include <assert.h>
#include <stdio.h>

typedef struct d3d_device {
    struct { uint32_t guest; } com;
    void *recording;
} d3d_device;
static d3d_device *g_d3d_device;
static int rhi_mode;
static uint32_t guest_devices[4];
#define MEM32(address) guest_devices[((address) - 0x10c) / 0x100]
/* DEVICE */

int main(void)
{
    RhiQuery q = {.refs = 1}, replacement = {.refs = 1};
    RhiHandle first = rhi_refs_create(RHI_REF_QUERY, 0x10000, 0x10004, &q, 8);
    q.handle = first;
    assert(rhi_query_borrow(0x10004) == &q);
    /* A last-hit cache must store the handle rather than an invalidated slot
     * pointer. Grow the backing slab while retaining the same live query. */
    for (unsigned i = 0; i < 8192; ++i)
        rhi_refs_create(RHI_REF_VERTEX, 0x100000 + i * 64, 0x100004 + i * 64, &q, 32);
    assert(rhi_query_borrow(0x10004) == &q);
    assert(rhi_query_borrow(0x10000) == &q);
    assert(rhi_query_borrow(0x10004) == &q);
    assert(!rhi_refs_borrow(0, RHI_REF_QUERY));
    assert(rhi_refs_borrow(0x10004, RHI_REF_QUERY) == first);
    assert(!rhi_query_borrow(0x100004)); /* wrong-kind pure probe */
    assert(!rhi_state_find(0x10004, RHI_REF_SAMPLER));
    assert(rhi_query_borrow(0x10004) == &q);
    assert(rhi_refs_retire(0x10000, RHI_REF_QUERY) == first);
    assert(!rhi_query_borrow(0x10004) && !rhi_query_borrow(0x10000));
    RhiHandle second = rhi_refs_create(RHI_REF_QUERY, 0x10000, 0x10004, &replacement, 8);
    replacement.handle = second;
    assert(second != first && rhi_query_borrow(0x10004) == &replacement);
    rhi_refs_reclaim(first);
    assert(rhi_query_borrow(0x10004) == &replacement);
    assert(rhi_refs_retire(0x10000, RHI_REF_QUERY) == second);
    rhi_refs_reclaim(second);
    RhiHandle third = rhi_refs_create(RHI_REF_QUERY, 0x10000, 0x10004, &q, 8);
    q.handle = third;
    assert(third != second && third != first && rhi_query_borrow(0x10004) == &q);
    assert(rhi_refs_retire(0x10004, RHI_REF_QUERY) == third);
    rhi_refs_reclaim(third);
    for (unsigned i = 0; i < 8192; ++i) {
        uint32_t guest = 0x100000 + i * 64;
        RhiHandle h = rhi_refs_borrow(guest + 4, RHI_REF_VERTEX);
        assert(h && rhi_refs_lookup(guest, RHI_REF_VERTEX) == h);
        assert(rhi_refs_retire(guest, RHI_REF_VERTEX) == h);
        rhi_refs_reclaim(h);
    }
    uint32_t fields[7] = {1, 2, 3, 4, 5, 6, 7};
    for (unsigned i = 0; i < 4096; ++i) {
        uint32_t guest = 0x400008 + i * 4096;
        rhi_state_create(RHI_REF_SAMPLER, guest, fields);
        RhiStateBlock *b = rhi_state_find(guest, RHI_REF_SAMPLER);
        assert(b && b->value[0] == 1);
    }
    for (unsigned i = 0; i < 4096; ++i) {
        uint32_t guest = 0x400008 + i * 4096;
        RhiHandle h = rhi_state_find(guest, RHI_REF_SAMPLER)->handle;
        assert(rhi_refs_retire(guest, RHI_REF_SAMPLER) == h);
        assert(!rhi_state_find(guest, RHI_REF_SAMPLER));
        rhi_refs_reclaim(h);
        fields[0] = 9;
        rhi_state_create(RHI_REF_SAMPLER, guest, fields);
        RhiStateBlock *b = rhi_state_find(guest, RHI_REF_SAMPLER);
        assert(b->handle != h && b->value[0] == 9);
        rhi_refs_reclaim(rhi_refs_retire(guest, RHI_REF_SAMPLER));
    }
    assert(rhi_context_legacy(0x100, 4, 4, &q) == &q);
    assert(rhi_context_binding.guest == 0x100 && rhi_context_binding.legacy == &q);
    assert(!rhi_context_legacy(0x100, 8, 4, &q));
    rhi_context_forget(&q);
    assert(!rhi_context_binding.legacy);
    RhiHandle empty = rhi_refs_create(RHI_REF_QUERY, 0x90000, 0x90004, NULL, 8);
    assert(!rhi_query_borrow(0x90004) && !rhi_query_borrow(0x90004));
    rhi_refs_reclaim(rhi_refs_retire(0x90000, RHI_REF_QUERY));
    (void)empty;
    d3d_device device = {.com = {4}};
    g_d3d_device = &device;
    guest_devices[0] = guest_devices[1] = 4;
    assert(rhi_device(0x100) == &device && rhi_device(0x100) == &device);
    assert(rhi_device(0x200) == &device && rhi_context_binding.guest == 0x200);
    guest_devices[1] = 8; assert(!rhi_device(0x200));
    device.recording = &q; assert(!rhi_device(0x100)); device.recording = NULL;
    rhi_context_forget(&device); assert(!rhi_context_binding.legacy);
    device.com.guest = 8;
    assert(rhi_device(0x200) == &device && rhi_context_binding.device == 8);
    rhi_context_forget(&device);
    device.com.guest = 0;
    assert(rhi_context_register(0x300, &device));
    rhi_context_binding = (RhiContextBinding){0x300, 0xFFFFFFFFu, &device};
    guest_devices[2] = 0x13572468u; /* mode 1 must key on the registered native RHI, not +0xC */
    rhi_mode = 1;
    assert(rhi_device(0x300) == &device && !rhi_device(0x200));
    rhi_context_unregister(0x300);
    rhi_mode = 0;
    RhiRefCounters c; rhi_refs_counters(&c);
    assert(!c.live && !c.pending && !c.stale && !c.wrong_kind);
    puts("LOOK cache growth/eviction/reuse/context lifecycle: stale=0 wrong-kind=0 PASS");
    /* Borrowed misses keep the existing diagnostic behavior. */
    assert(!rhi_refs_borrow(0x10004, RHI_REF_QUERY));
    rhi_refs_create(RHI_REF_VERTEX, 0x10000, 0x10004, &q, 16);
    assert(!rhi_refs_borrow(0x10004, RHI_REF_INDEX));
    rhi_refs_counters(&c); assert(c.stale == 1 && c.wrong_kind == 1);
    rhi_refs_reclaim(rhi_refs_retire(0x10000, RHI_REF_VERTEX));
    return 0;
}
