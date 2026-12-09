/* Behavioral FR10 checks compiled with the production buffer and device paths. */
static void call_buffer(uint32_t guest, unsigned slot, unsigned argc, uint32_t *args) {
    args[0] = guest; stack(argc, args);
    uint32_t table = MEM32(guest); assert(table);
    uint32_t thunk = MEM32(table + slot * 4); assert(thunk && thunk <= 14);
    buffer_methods[thunk - 1]();
}
static void fr10_hooks(void) {
    rhi_mode = 2; rhi_trace_enabled = 0;
    MEM32(0x500) = 0x600; MEM32(0x600) = 1; MEM32(0x604) = 2; MEM32(0x608) = 3;
    memset(GPTR(0x700), 0x47, 64);
    unsigned create_before = native_creates, lock_before = native_locks, unlock_before = native_unlocks;
    uint64_t mismatches = buffer_counts.mismatches;
    uint32_t a[] = {0x400, 64, 0x500, 0}; stack(4, a); rhi_create_vertex_buffer();
    uint32_t ref = MEM32(0x400);
    assert(native_creates > create_before);
    assert(gpu_next == 1); /* threaded: no second driver create is queued */
    uint32_t la[] = {ref, 16, 8, 0}; stack(4, la); rhi_lock_vertex_buffer();
    assert(native_locks > lock_before); memset(GPTR(g_eax), 0x55, 8);
    uint32_t ra[] = {ref}; stack(1, ra); rhi_unlock_vertex_buffer();
    (void)unlock_before;
    la[3] = 1; stack(4, la); rhi_lock_vertex_buffer();
    stack(1, ra); rhi_unlock_vertex_buffer();
    stack(1, ra); rhi_vertex_buffer_addref(); assert(g_eax == 2);
    stack(1, ra); rhi_vertex_buffer_refcount(); assert(g_eax == 2);
    stack(1, ra); rhi_vertex_buffer_removeref(); assert(g_eax == 1);
    stack(1, ra); rhi_vertex_buffer_removeref(); assert(g_eax == 0);
    assert(buffer_counts.mismatches == mismatches);
    drain(); assert(gpu_next == 2); /* exactly one legacy GPU object */
}
static int fr10(int finding) {
    memory = mmap(NULL, 32u * 1024u * 1024u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(memory != MAP_FAILED); threaded = 1; rhi_mode = 1;
    if (finding == 2) { fr10_hooks(); goto done; }
    unsigned char data[8192]; memset(data, 0x25, sizeof data);
    RhiBuffer *n = rhi_buffer_create(&device, 0, sizeof data, 0x208, 0, 0, data, sizeof data);
    assert(n); d3d_buffer *b = n->backend; drain();
    uint32_t out;
    if (finding == 1) {
        assert(!api_set_stream_source(&device, 0, n->guest, 4, 16));
        uint32_t a[] = {0, 0, 0x400, 0x404, 0x408}; stack(5, a); dev_GetStreamSource();
        uint32_t guest = MEM32(0x400); assert(guest && MEM32(guest));
        uint32_t desc[] = {guest, 0x900}; call_buffer(guest, 13, 2, desc);
        assert(!g_eax && MEM32(0x910) == sizeof data);
        uint32_t lock[] = {guest, 64, 16, 0x400, 0}; call_buffer(guest, 11, 5, lock);
        assert(!g_eax && MEM32(0x400) == b->shadow + 64); memset(GPTR(MEM32(0x400)), 0x51, 16);
        uint32_t one[] = {guest}; call_buffer(guest, 12, 1, one); assert(!g_eax);
        uint32_t query[] = {guest, 0x800, 0x400}; call_buffer(guest, 0, 3, query);
        assert(!g_eax && MEM32(0x400) == guest);
        call_buffer(guest, 2, 1, one); assert(g_eax == 3);
        call_buffer(guest, 2, 1, one); assert(g_eax == 2);
        unbind_up_stream(&device);
        /* Also exercise GetIndices through the same COM dispatch contract. */
        RhiBuffer *ib = rhi_buffer_create(&device, 1, 64, 0, 101, 1, data, 64);
        assert(!api_set_indices(&device, ib->guest));
        uint32_t ia[] = {0, 0x400}; stack(2, ia); dev_GetIndices();
        uint32_t ig = MEM32(0x400); uint32_t io[] = {ig}; call_buffer(ig, 2, 1, io); assert(g_eax == 2);
        assert(!api_set_indices(&device, 0)); rhi_buffer_release(ib);
    } else if (finding == 3) {
        queue_reader(b, 0, 16, 0x25);
        assert(!rhi_buffer_lock(n, 64, 16, D3DLOCK_NOOVERWRITE, &out));
        uint32_t open = b->shadow;
        uint32_t nested;
        assert(!rhi_buffer_lock(n, 128, 16, D3DLOCK_DISCARD, &nested));
        drain(); shadow_collect(0); assert(b->shadow == open);
        assert(!api_set_stream_source(&device, 0, n->guest, 0, 16));
        uint32_t draw[] = {0, 4, 0, 1}; stack(4, draw); dev_DrawPrimitive();
        assert(g_eax == D3DERR_INVALIDCALL && !submitted_draws);
        uint32_t native_draw[] = {0, 0, 1}; stack(3, native_draw); rhi_draw_primitive();
        assert(g_eax == D3DERR_INVALIDCALL && !submitted_draws);
        memset(GPTR(out), 0x31, 16); memset(GPTR(nested), 0x32, 16);
        assert(!rhi_buffer_unlock(n) && !rhi_buffer_unlock(n)); unbind_up_stream(&device);
        RhiBuffer *ib = rhi_buffer_create(&device, 1, 64, 0, 101, 1, data, 64);
        assert(!api_set_indices(&device, ib->guest));
        assert(!rhi_buffer_lock(ib, 0, 16, 0, &out));
        uint32_t indexed[] = {0, 4, 0, 0, 3, 0, 1}; stack(7, indexed); dev_DrawIndexedPrimitive();
        assert(g_eax == D3DERR_INVALIDCALL && !submitted_draws);
        uint32_t native_indexed[] = {ib->guest + 4, 0, 0, 0, 3, 0, 1}; stack(7, native_indexed); rhi_draw_indexed_primitive();
        assert(g_eax == D3DERR_INVALIDCALL && !submitted_draws);
        assert(!rhi_buffer_unlock(ib)); assert(!api_set_indices(&device, 0)); rhi_buffer_release(ib);
    } else if (finding == 4) {
        assert(!rhi_buffer_lock(n, 0, 0, D3DLOCK_NOOVERWRITE, &out));
        memset(GPTR(out), 0x25, b->size); assert(!rhi_buffer_unlock(n)); drain();
        queue_reader(b, 0, 16, 0x25);
        assert(!rhi_buffer_lock(n, 64, 16, D3DLOCK_NOOVERWRITE, &out));
        watched_lo = (uintptr_t)GPTR(out); watched_hi = watched_lo + 16;
        memset(GPTR(out), 0x55, 16); drain();
        watched_lo = watched_hi = 0;
        assert(!rhi_buffer_unlock(n));
        /* Eager unlock reads a frozen copy even if it covers the new lock. */
        RhiBuffer *e = rhi_buffer_create(&device, 0, 128, 0, 0, 1, data, 128);
        d3d_buffer *eb = e->backend;
        assert(!rhi_buffer_lock(e, 64, 16, D3DLOCK_NOOVERWRITE, &out));
        watched_lo = (uintptr_t)GPTR(out); watched_hi = watched_lo + 16;
        memset(GPTR(out), 0x55, 16); drain(); watched_lo = watched_hi = 0;
        assert(!rhi_buffer_unlock(e)); drain(); rhi_buffer_release(e);
        (void)eb;
    } else if (finding == 5) {
        out = 0xfeed;
        assert(rhi_buffer_lock(n, n->size, 1, 0, &out) == D3DERR_INVALIDCALL && out == 0xfeed);
        assert(rhi_buffer_lock(n, n->size, 0, 0, &out) == D3DERR_INVALIDCALL && out == 0xfeed);
        assert(!rhi_buffer_lock(n, n->size - 1, UINT32_MAX, 0, &out)); assert(!rhi_buffer_unlock(n));
    } else if (finding == 6) {
        queue_reader(b, 0, 16, 0x25); rhi_buffer_release(n); n = NULL;
        assert(retired_count); drain();
        uint32_t present[] = {0, 0, 0, 0, 0}; stack(5, present); dev_Present();
        assert(!retired_count);
    }
    if (n) rhi_buffer_release(n);
    drain(); shadow_collect(0);
done:
    shadow_collect(0); gpu_fence(); free(retired);
    assert(!buffer_comparisons && !buffer_staging);
    munmap(memory, 32u * 1024u * 1024u);
    printf("FR10 finding %d PASS\n", finding); return 0;
}
