/* Host fixture, linked against the production registry and extracted ABI/queue adapters.
 * RHI_INSTANCE_BYTES and RHI_COM_OFFSET are supplied by test_rhi_context.py from
 * generated/ut3/functions_0692.c (ctor 0158D870, allocator 0158DD20, cleanup 0158CD20). */
#ifndef RHI_INSTANCE_BYTES
#error guest RHI size must come from the generated allocator
#endif
#ifndef RHI_COM_OFFSET
#error guest COM slot must come from the generated RHI
#endif
#include "rhi_context.h"
#include <assert.h>
#include <stdint.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

static uint32_t memory[4096], g_esp, g_ecx;
#define MEM32(address) memory[(address) / 4]
typedef void (*d3d_rt_fn)(void *);
static struct { d3d_rt_fn fn; RhiHandle handle; } queued[32768];
static unsigned queued_count;
static int inline_mode;
static void d3d_rt_call(d3d_rt_fn fn, const void *args, uint32_t size)
{
    assert(size == sizeof(RhiHandle));
    if (inline_mode) fn((void *)args);
    else {
        assert(queued_count < 32768);
        queued[queued_count].fn = fn;
        queued[queued_count++].handle = *(const RhiHandle *)args;
    }
}
static void drain(void)
{
    for (unsigned i = 0; i < queued_count; ++i) queued[i].fn(&queued[i].handle);
    queued_count = 0;
}
static void *drain_thread(void *unused) { (void)unused; drain(); return NULL; }
static void sub_01592A90(void)
{
    /* Model ret 0x14 and a hidden result independent of caller-visible EAX. */
    MEM32(MEM32(g_esp + 4)) = 0x808;
    g_esp += 24;
}
static void sub_01592BA0(void)
{
    RhiRefCounters c; rhi_refs_counters(&c);
    assert(g_ecx == 0x800 && c.live == 0);
    g_esp += 8;
}
static void rhi_shadow_bss_create(void);
static void rhi_shadow_bss_destroy(void);

int main(void)
{
    int payload;
    RhiHandle h = rhi_refs_create(RHI_REF_VERTEX, 0x10000, 0x10004, &payload, 64);
    assert(rhi_refs_lookup(0, RHI_REF_VERTEX) == 0);
    assert(rhi_refs_lookup(0x10000, RHI_REF_VERTEX) == h);
    assert(rhi_refs_lookup(0x10004, RHI_REF_VERTEX) == h);
    assert(rhi_refs_alias(h, 0x10008) && rhi_refs_alias(h, 0x10008));
    assert(rhi_refs_legacy(h, RHI_REF_VERTEX) == &payload);
    assert(rhi_refs_range(h, RHI_REF_VERTEX, 64, 0));
    assert(rhi_refs_range(h, RHI_REF_VERTEX, 48, 16));
    assert(!rhi_refs_range(h, RHI_REF_VERTEX, UINT32_MAX, 8));
    assert(!rhi_refs_range(h, RHI_REF_VERTEX, 60, UINT32_MAX));
    rhi_producer.streams[0] = h;
    rhi_shadow_retire(0x10004, RHI_REF_VERTEX);
    assert(!rhi_producer.streams[0]);
    /* Guest address reuse is allowed before the old queue record retires. */
    RhiHandle next = rhi_refs_create(RHI_REF_VERTEX, 0x10000, 0x10004, &payload, 64);
    assert((uint32_t)next != (uint32_t)h);
    drain();
    RhiHandle reused = rhi_refs_create(RHI_REF_INDEX, 0x20000, 0x20004, &payload, 32);
    assert((uint32_t)reused == (uint32_t)h && reused != h);
    assert(rhi_refs_lookup(0x10000, RHI_REF_VERTEX) == next);
    rhi_shadow_retire(0x10000, RHI_REF_VERTEX);
    rhi_shadow_retire(0x20000, RHI_REF_INDEX);
    drain();

    /* Exercise table growth, colliding aliases, tombstone rebuild and slot reuse. */
    for (unsigned pass = 0; pass < 3; ++pass) {
        for (uint32_t i = 0; i < 8192; ++i)
            rhi_refs_create(RHI_REF_VERTEX, 0x100000 + i * 16, 0x100004 + i * 16, &payload, i);
        for (uint32_t i = 0; i < 8192; ++i) {
            assert(rhi_refs_lookup(0x100004 + i * 16, RHI_REF_VERTEX));
            rhi_shadow_retire(0x100000 + i * 16, RHI_REF_VERTEX);
        }
        /* Reclamation may run while the producer grows/reuses the slab. */
        pthread_t consumer;
        assert(!pthread_create(&consumer, NULL, drain_thread, NULL));
        for (uint32_t i = 0; i < 4096; ++i)
            rhi_refs_create(RHI_REF_INDEX, 0x200000 + i * 16, 0x200004 + i * 16, &payload, i);
        assert(!pthread_join(consumer, NULL));
        for (uint32_t i = 0; i < 4096; ++i) rhi_shadow_retire(0x200000 + i * 16, RHI_REF_INDEX);
        drain();
    }
    inline_mode = 1;
    h = rhi_refs_create(RHI_REF_INDEX, 0x30000, 0x30004, &payload, 16);
    rhi_shadow_retire(0x30000, RHI_REF_INDEX);
    RhiRefCounters c; rhi_refs_counters(&c);
    assert(!c.live && !c.pending && !c.stale && !c.wrong_kind);

    for (inline_mode = 0; inline_mode < 2; ++inline_mode) {
        g_esp = 0x100; MEM32(0x104) = 0x400;
        rhi_shadow_bss_create();
        assert(g_esp == 0x118 && MEM32(0x400) == 0x808);
        h = rhi_refs_lookup(0x808, RHI_REF_BSS);
        assert(h == rhi_refs_lookup(0x800, RHI_REF_BSS));
        /* PS is base+16, or ref+8: ranges use the allocation base. */
        assert(rhi_refs_range(h, RHI_REF_BSS, 16, 4));
        assert(rhi_refs_range(h, RHI_REF_BSS, 8 + 8, 4));
        assert(rhi_refs_range(h, RHI_REF_BSS, 20, 0));
        assert(!rhi_refs_range(h, RHI_REF_BSS, 17, 4));
        assert(!rhi_refs_range(h, RHI_REF_BSS, 20, 1));
        rhi_refs_bind_changed(&rhi_producer.bss, 0x808, RHI_REF_BSS);
        assert(rhi_producer.bss.handle == h);
        g_ecx = 0x800; rhi_shadow_bss_destroy();
        assert(g_esp == 0x120 && !rhi_producer.bss.guest);
        drain();
    }
    assert(rhi_context_legacy(0x100, 4, 4, &payload) == &payload);
    assert(rhi_context_legacy(0x200, 4, 4, &payload) == &payload);
    assert(!rhi_context_legacy(0x100, 8, 4, &payload));
    assert(rhi_context_legacy(0x100, 4, 4, &payload) == &payload);
    rhi_context_forget(&payload);
    assert(rhi_context_legacy(0x100, 8, 8, &payload) == &payload);
    rhi_context_forget(&payload);
    rhi_refs_counters(&c);
    assert(!c.live && !c.pending && !c.stale && !c.wrong_kind);
    puts("normal lifecycle: live=0 pending=0 stale=0 wrong-kind=0");

    /* Intentional negative lookups must be rejected and counted precisely. */
    assert(!rhi_refs_legacy(h, RHI_REF_BSS));
    assert(!rhi_refs_lookup(0x808, RHI_REF_BSS));
    assert(!rhi_refs_alias(h, 0x804));
    h = rhi_refs_create(RHI_REF_VERTEX, 0x10000, 0x10004, &payload, 64);
    assert(!rhi_refs_lookup(0x10004, RHI_REF_INDEX));
    assert(!rhi_refs_legacy(h, RHI_REF_INDEX));
    assert(!rhi_refs_alias(h, 0) && !rhi_refs_alias(h, UINT32_MAX));
    rhi_refs_counters(&c);
    assert(c.stale == 3 && c.wrong_kind == 2);
    rhi_shadow_retire(0x10000, RHI_REF_VERTEX);
    puts("PASS: generation, aliases, bounds, reuse, hidden return, destructor, queue/inline, context");

    /* Guest instance key. The object is RHI_INSTANCE_BYTES and the COM device
     * lives at +RHI_COM_OFFSET; the registry key is the instance base. */
    int host;
    const uint32_t rhi = 0x20001000;
    assert(RHI_INSTANCE_BYTES == 0xA4 && RHI_COM_OFFSET == 0xC);
    RhiContext *ctx = rhi_context_register(rhi, &host);
    uint32_t epoch = rhi_context_epoch(ctx);
    assert(ctx && epoch && rhi_context_lookup(rhi) == ctx);
    assert(rhi_context_lookup(rhi) == ctx); /* last-hit cache */
    assert(!rhi_context_lookup(rhi + RHI_COM_OFFSET)); /* COM slot is not the instance */
    assert(!rhi_context_lookup(0x20002000));
    assert(!rhi_context_lookup(0));
    rhi_context_unregister(rhi);
    assert(!rhi_context_lookup(rhi));
    RhiContext *again = rhi_context_register(rhi, &host);
    assert(again && rhi_context_epoch(again) != epoch && rhi_context_lookup(rhi) == again);

    /* No COM device: com.guest stays 0 and lookup still resolves the instance. */
    rhi_context_associate(rhi, 0, 0);
    assert(rhi_context_assoc_mode(again) == 0 && rhi_context_com_guest(again) == 0);
    assert(rhi_context_lookup(rhi) == again);
    assert(rhi_context_accept(rhi, 0, 0, &host, 0) == &host);
    assert(!rhi_context_accept(rhi, 4, 0, &host, 0)); /* RHI+0xC disagrees */
    assert(!rhi_context_accept(0x20002000, 0, 0, &host, 0)); /* foreign instance */

    /* Modes 0 and 2 keep the com.guest association. A mismatch is foreign. */
    rhi_context_associate(rhi, 0x44, 0);
    assert(rhi_context_com_guest(again) == 0x44 && rhi_context_assoc_mode(again) == 0);
    assert(rhi_context_accept(rhi, 0x44, 0x44, &host, 0) == &host);
    assert(!rhi_context_accept(rhi, 0x45, 0x44, &host, 0));
    int other;
    assert(!rhi_context_accept(rhi, 0x44, 0x44, &other, 0));
    rhi_context_associate(rhi, 0x44, 2);
    assert(rhi_context_assoc_mode(again) == 2 && rhi_context_com_guest(again) == 0x44);
    assert(rhi_context_accept(rhi, 0x44, 0x44, &host, 2) == &host);
    assert(!rhi_context_accept(rhi, 0x45, 0x44, &host, 2));

    /* Mode 1 does not record an association and still uses rhi_context_legacy. */
    rhi_context_associate(rhi, 0x99, 1);
    assert(rhi_context_assoc_mode(again) == 2 && rhi_context_com_guest(again) == 0x44);
    assert(rhi_context_accept(rhi, 0x44, 0x44, &host, 1) == &host);
    assert(!rhi_context_accept(rhi, 0x45, 0x44, &host, 1));
    int mode1;
    assert(rhi_context_accept(0x300, 8, 8, &mode1, 1) == &mode1);
    assert(!rhi_context_accept(0x300, 4, 8, &mode1, 1));
    rhi_context_forget(&mode1);
    rhi_context_unregister(rhi);
    assert(!rhi_context_lookup(rhi));
    puts("PASS: guest RHI register/lookup/unregister, reuse, foreign, com.guest 0, modes 0/2");
    return 0;
}
