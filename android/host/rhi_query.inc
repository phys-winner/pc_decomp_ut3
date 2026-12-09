/* FD3D9 query family: all seven operation/ref slots plus reset. Native tokens
 * never enter a lifted/COM fallback, including during the diagnostic rhi-flip.
 * Mode 2 runs each original once and compares pure decodes/observed results. */
extern void sub_01590ED0(void), sub_01590C10(void), sub_01590FA0(void);
extern void sub_01596700(void), sub_01596730(void);
extern void sub_0158D750(void), sub_0158D770(void), sub_0158D790(void);

static void rhi_query_trace(unsigned counter)
{ if (__builtin_expect(rhi_trace_enabled, 0)) rhi_query_count(counter); }

static void rhi_query_compare(int match)
{
    rhi_query_trace(RHI_QUERY_COMPARE);
    if (!match) {
        rhi_query_count(RHI_QUERY_MISMATCH);
        void_log("[rhi-query] compare mismatch");
    }
}

extern int rhi_boot_native_enabled(void);
static void rhi_create_query(void)
{
    uint32_t sp = g_esp, out = ARG(0);
    d3d_device *d = rhi_mode == 1 ? rhi_device(g_ecx) : NULL;
    if (!d) {
        if (rhi_boot_native_enabled())
            void_fatal("[rhi-boot] CreateOcclusionQuery cannot use legacy device: rhi=%08X out=%08X", g_ecx, out);
        rhi_query_trace(RHI_QUERY_FALLBACK);
        sub_01590ED0();
        if (rhi_mode == 2) {
            RhiQuerySnapshot snap;
            rhi_query_compare(rhi_query_snapshot(MEM32(out), &snap) && snap.refs == 1 && snap.state == 0);
        }
        return;
    }
    RhiQuery *q = rhi_query_create(d);
    MEM32(out) = q->guest + 4;
    rhi_query_trace(RHI_QUERY_CREATE);
    rhi_return(sp, 4, out);
}

static __attribute__((cold, noinline)) void rhi_query_ref_fallback(uint32_t ref, int delta, void_fn original)
{
    RhiQuerySnapshot before, after;
    int compare = rhi_mode == 2 && rhi_query_snapshot(ref, &before);
    rhi_query_trace(RHI_QUERY_FALLBACK);
    original();
    if (compare) {
        uint32_t want = before.refs + (uint32_t)delta;
        /* Final Release has already destroyed the allocation. */
        rhi_query_compare(g_eax == want && (!want ||
            (rhi_query_snapshot(ref, &after) && after.refs == want)));
    }
}
static void rhi_query_ref(int delta, void_fn original)
{
    uint32_t sp = g_esp, ref = ARG(0);
    RhiQuery *q = rhi_query_borrow(ref);
    if (!q) { rhi_query_ref_fallback(ref, delta, original); return; }
    /* Producer ownership is one plain increment/decrement, no COM or
     * queue entry except the final release. Registry lookup takes no lock.
     * Cold compare snapshots stay outside the hot hook's stack frame. */
    uint32_t result = delta > 0 ? ++q->refs : delta < 0 ? rhi_query_release(q) : q->refs;
    if (delta) MEM32(sp + 4) = ref - 4; /* tail-called AddRef/Release rewrites its argument */
    rhi_query_trace(RHI_QUERY_REF);
    rhi_return(sp, 4, result);
}
static void rhi_query_addref(void) { rhi_query_ref(1, sub_0158D750); }
static void rhi_query_removeref(void) { rhi_query_ref(-1, sub_0158D770); }
static void rhi_query_refcount(void) { rhi_query_ref(0, sub_0158D790); }

static void rhi_issue_query(uint32_t flags, void_fn original)
{
    uint32_t sp = g_esp, ref = ARG(0);
    RhiQuery *q = rhi_query_borrow(ref);
    if (q) {
        rhi_query_trace(RHI_QUERY_ISSUE);
        rhi_return(sp, 4, rhi_query_issue(q, flags));
        return;
    }
    RhiQuerySnapshot before, after;
    int compare = rhi_mode == 2 && rhi_query_snapshot(ref, &before);
    rhi_query_trace(RHI_QUERY_FALLBACK);
    original();
    if (compare) {
        uint32_t state = flags == 2 ? 1 : before.state == 1 ? 2 : before.state;
        uint32_t serial = before.serial + (flags == 1 && before.state == 1);
        rhi_query_compare(g_eax == 0 && rhi_query_snapshot(ref, &after) &&
            after.serial == serial && after.state == state);
    }
}
static void rhi_begin_query(void) { rhi_issue_query(2, sub_01596700); }
static void rhi_end_query(void) { rhi_issue_query(1, sub_01596730); }

static void rhi_reset_query(void)
{
    if (!rhi_query_borrow(ARG(0))) { sub_01590C10(); return; }
    /* PC reset is ret 4: preserve EAX and flags, never clear the last result. */
    g_esp += 8;
}

static void rhi_get_query_result(void)
{
    uint32_t sp = g_esp, ref = ARG(0), out = ARG(1), wait = ARG(2);
    RhiQuery *q = rhi_query_borrow(ref);
    if (q) {
        rhi_return(sp, 12, rhi_query_wait_data(g_ecx, q, out, 4, wait));
        return;
    }
    RhiQuerySnapshot before, after;
    int compare = rhi_mode == 2 && rhi_query_snapshot(ref, &before);
    uint32_t saved = compare && out ? MEM32(out) : 0;
    rhi_query_trace(RHI_QUERY_FALLBACK);
    sub_01590FA0();
    if (compare) {
        /* A first successful poll (including completion during a wait) must
         * compare the newly published value. Pending only promises not to
         * touch output; GPU completion after that return is allowed. */
        int match = g_eax == 1 ? rhi_query_snapshot(ref, &after) &&
            after.serial == before.serial && after.ready && (!out || MEM32(out) == after.value) :
            g_eax == 0 && (!out || MEM32(out) == saved);
        rhi_query_compare(match);
    }
}
