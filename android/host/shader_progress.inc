/* How far the compilation of a load's shaders is, as the player sees it (included by d3dx9.c).
 *
 * The caller names the cost of what the load still has to compile each time the game turns to
 * another material, and the cost of each shader as it is answered. The position is the part of the
 * cost already paid. The costs are estimates, so the position never goes back and stays under its
 * end while shaders are still asked for. The counts are exact: shaders answered, and materials
 * that have no compiled shaders (done, and known so far). */
typedef struct {
    uint32_t shaders, done, total;     /* for the text */
    uint32_t position;                 /* 0..PROGRESS_FULL */
    uint64_t paid, rest, current;      /* cost paid; of the waiting materials; left of the current one */
} shader_progress;
#define PROGRESS_FULL 1000u
#define PROGRESS_LAST 990u

static void progress_place(shader_progress *p)
{
    uint64_t all = p->paid + p->rest + p->current, at;
    if (!p->total || !all) return;
    at = p->paid * PROGRESS_FULL / all;
    if (at > PROGRESS_LAST) at = PROGRESS_LAST;
    if (at > p->position) p->position = (uint32_t)at;
}

/* Another material: `current` is its cost, `rest` that of those after it. */
static void progress_material(shader_progress *p, uint64_t current, uint64_t rest, uint32_t done, uint32_t total)
{
    p->current = current;
    p->rest = rest;
    if (total > p->total) p->total = total;
    if (done > p->done) p->done = done;
    if (p->done > p->total) p->done = p->total;
    progress_place(p);
}

static void progress_shader(shader_progress *p, uint32_t cost)
{
    ++p->shaders;
    p->paid += cost;
    p->current = p->current > cost ? p->current - cost : 0;
    progress_place(p);
}

/* For GameActivity.nativeShaderProgress: shaders << 42 | done << 26 | total << 10 | position. */
static uint64_t progress_pack(const shader_progress *p)
{
    uint64_t shaders = p->shaders > 0xFFFFFu ? 0xFFFFFu : p->shaders, done = p->done, total = p->total;
    if (total > 0xFFFFu) total = 0xFFFFu;
    if (done > total) done = total;
    return shaders << 42 | done << 26 | total << 10 | p->position;
}
