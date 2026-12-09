typedef struct vk_occlusion {
    uint64_t samples, fence_serial, submission_serial;
    uint32_t generation, pending;
} vk_occlusion;

typedef struct { vk_occlusion *query; uint32_t generation; } vk_query_readback;
static vk_query_readback vk_query_slots[VK_FRAME_COUNT][VK_QUERY_CAPACITY];
static vk_occlusion *vk_logical_query;
static uint32_t vk_active_query = UINT32_MAX;

/* App-data switches accept 0/1; empty legacy marker files still mean on.
 * A fallback of -1 distinguishes an absent override from an explicit zero. */
static int vk_userdata_switch(const char *name, int fallback)
{
    char path[1100];
    snprintf(path, sizeof path, "%s/%s", void_data_dir(), name);
    FILE *file = fopen(path, "rb");
    if (!file) return fallback;
    int value = fgetc(file);
    fclose(file);
    return value == '0' ? 0 : value == '1' || value == EOF ? 1 : fallback;
}

static int vk_no_precise_enabled(void)
{
    static int on = -1;
    if (on < 0) {
        on = vk_userdata_switch("vulkan-no-precise", 0);
        void_log("[vk] vulkan-no-precise=%d", on);
    }
    return on;
}

static int vk_query_submit_enabled(void)
{
    static int on = -1;
    if (on < 0) {
        on = vk_userdata_switch("vulkan-query-submit", 1);
        void_log("[vk] vulkan-query-submit=%d", on);
    }
    return on;
}

static void vk_query_submit_after_pass(enum vk_pass_break reason)
{
    if (reason != VK_BREAK_DEPTH && reason != VK_BREAK_COLOR && reason != VK_BREAK_QUERY) return;
    if (!vk_query_submit_enabled() || !vk.recording || !vk_current()->next_query ||
        vk_logical_query || vk_early_submits_frame >= 2) return;
    vk_submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
    ++vk_early_submits_frame;
    ++vk_early_submits;
}

/* Developer A/B of the driver's cost of occlusion queries: userdata/vulkan-no-queries records none and
 * answers every occlusion query "visible" at once (no culling by queries). */
static int vk_queries_off(void)
{
    static int off = -1;
    if (off < 0) {
        off = vk_userdata_switch("vulkan-no-queries", 0);
        void_log("[vk] vulkan-no-queries=%d: %s", off,
            off ? "occlusion queries answered visible, none recorded" : "occlusion queries recorded");
    }
    return off;
}

/* Adreno 650 on Qualcomm's driver drops GMEM binning for a pass that contains occlusion queries
 * (+86% FPS on WAR-Torlan when those draws get their own passes). On by default only for that
 * driver on Adreno 6xx or older; vulkan-query-pass forces on, vulkan-no-query-pass forces off. */
static int vk_query_pass(void)
{
    static int on = -1;
    if (on < 0) {
        const char *reason;
        int disable = vk_userdata_switch("vulkan-no-query-pass", -1);
        int enable = vk_userdata_switch("vulkan-query-pass", -1);
        if (disable == 1) {
            on = 0;
            reason = "developer switch vulkan-no-query-pass";
        } else if (enable >= 0) {
            on = enable;
            reason = "developer switch vulkan-query-pass";
        } else if (vk_driver_mode == VK_DRIVER_SYSTEM && vk.props.vendorID == 0x5143 &&
                   (vk.props.deviceID >> 24) >= 1 && (vk.props.deviceID >> 24) <= 6) {
            on = 1;
            reason = "Qualcomm driver on Adreno 6xx or older";
        } else {
            on = 0;
            reason = "default";
        }
        void_log("[vk] occlusion-query draws in own render passes: %s (%s)", on ? "on" : "off", reason);
    }
    return on;
}

static void vk_split_query(void)
{
    if (vk_active_query == UINT32_MAX) return;
    vk_frame *frame = vk_current();
    vkCmdEndQuery(frame->commands, frame->queries, vk_active_query);
    vk_active_query = UINT32_MAX;
}

static void vk_prepare_query_space(void)
{
    if (vk_logical_query && vk_current()->next_query == VK_QUERY_CAPACITY) {
        vk_end_pass_reason(VK_BREAK_QUERY);
        vk_submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
    }
}

static void vk_query_before_draw(void)
{
    if (!vk_logical_query || vk_active_query != UINT32_MAX || vk_queries_off()) return;
    vk_frame *frame = vk_current();
    if (frame->next_query == VK_QUERY_CAPACITY) void_fatal("Vulkan query pool exhausted inside a render pass");
    uint32_t slot = frame->next_query++;
    vk_query_slots[vk.index][slot] = (vk_query_readback){vk_logical_query, vk_logical_query->generation};
    ++vk_logical_query->pending;
    vk_logical_query->submission_serial = frame->serial;
    /* Unsupported drivers retain their non-precise occlusion results. */
    vkCmdBeginQuery(frame->commands, frame->queries, slot,
        vk.precise_occlusion ? VK_QUERY_CONTROL_PRECISE_BIT : 0);
    vk_active_query = slot;
}

/* A slot's count is read once after its fence and retained on the logical
 * query. Multiple render passes can contribute to a single D3D query. */
static void vk_read_queries(vk_frame *frame)
{
    if (!frame->next_query) return;
    static uint64_t results[VK_QUERY_CAPACITY];
    uint32_t count = frame->next_query;
    vk_require(vkGetQueryPoolResults(vk.device, frame->queries, 0, count,
        count * sizeof *results, results, sizeof *results, VK_QUERY_RESULT_64_BIT), "read occlusion results");
    vk_query_readback *slots = vk_query_slots[frame - vk.frames];
    for (uint32_t i = 0; i < count; ++i) {
        vk_occlusion *query = slots[i].query;
        if (query && slots[i].generation == query->generation) {
            /* Non-precise results are visibility, including across pass splits. */
            if (vk_no_precise_enabled()) query->samples |= !!results[i];
            else query->samples += results[i];
            --query->pending;
        }
    }
    frame->next_query = 0;
}

static void vk_query_reap(void)
{
    for (unsigned i = 0; i < VK_FRAME_COUNT; ++i) {
        vk_frame *f = &vk.frames[i];
        if (!f->submitted) continue;
        VkResult result = vkGetFenceStatus(vk.device, f->complete);
        if (result == VK_NOT_READY) continue;
        vk_require(result, "check completion fence");
        if (vk.completed < f->serial) vk.completed = f->serial;
        vk_read_queries(f);
        f->submitted = 0;
    }
}

int d3d_vk_query_issue(d3d_query *q, uint32_t flags)
{
    vk_occlusion *state = QRY_RT(q)->vk;
    if (!state && !(QRY_RT(q)->vk = state = calloc(1, sizeof *state)))
        void_fatal("Vulkan query exhausted host memory");
    if (q->type == 8 && (flags & 1)) {
        /* Starting a command buffer here, just after present retired the frame, would tie the event to
         * the next frame and force a mid-frame submit before the event can complete. */
        if (vk.recording || !vk.submitted_serial) {
            vk_begin();
            state->fence_serial = vk_current()->serial;
        } else {
            state->fence_serial = vk.submitted_serial;
        }
        return 1;
    }
    if (q->type != 9) return 0;
    if (flags & 2) {
        vk_split_query();
        vk_logical_query = state;
        ++state->generation;
        state->samples = state->pending = 0;
        q->issued = 1;
    }
    if (!(flags & 1) || !q->issued) return 0;
    if (vk_logical_query == state) {
        vk_split_query();
        vk_logical_query = NULL;
    }
    q->issued = 0;
    return 1;
}

int d3d_vk_query_ready(d3d_query *q, uint32_t *samples)
{
    const vk_occlusion *state = QRY_RT(q)->vk;
    vk_query_reap();
    if (!state) return 0;
    if (q->type == 8) return state->fence_serial && state->fence_serial <= vk.completed;
    if (vk_queries_off()) { *samples = 1; return 1; }
    if (state->pending) return 0;
    *samples = state->samples > UINT32_MAX ? UINT32_MAX : (uint32_t)state->samples;
    return 1;
}

void d3d_vk_query_flush(void)
{
    vk_end_pass_reason(VK_BREAK_QUERY);
    vk_submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
}

int d3d_vk_query_needs_submit(d3d_query *q)
{
    const vk_occlusion *state = QRY_RT(q)->vk;
    if (!state || !vk.recording) return 0;
    return (q->type == 8 ? state->fence_serial : state->submission_serial) == vk_current()->serial;
}

void d3d_vk_query_free(d3d_query *q)
{
    vk_occlusion *state = QRY_RT(q)->vk;
    if (!state) return;
    if (state == vk_logical_query) {
        vk_split_query();
        vk_logical_query = NULL;
    }
    for (unsigned f = 0; f < VK_FRAME_COUNT; ++f)
        for (uint32_t i = 0; i < vk.frames[f].next_query; ++i)
            if (vk_query_slots[f][i].query == state) vk_query_slots[f][i].query = NULL;
    free(state);
}
