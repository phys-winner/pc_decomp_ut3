/* Guest #UD delivery for the 3DNow support probe. No reciprocal is computed. */
#ifndef UT3_PROBE_UD_H
#define UT3_PROBE_UD_H
#include <stdint.h>

/* Returns 0 when a handler accepts continue-search until the chain ends,
 * -1 when a handler asks to continue execution, -2 on any other disposition,
 * -3 when the frame is not readable. code_out is STATUS_ILLEGAL_INSTRUCTION. */
static inline int ut3_seh_ud_walk(uint32_t frame,
    int (*readable)(uint32_t address, uint32_t size, void *ud),
    uint32_t (*read32)(uint32_t address, void *ud),
    uint32_t (*call_handler)(uint32_t handler, uint32_t frame, uint32_t pc, void *ud),
    uint32_t pc, uint32_t *code_out, void *ud)
{
    *code_out = 0xC000001Du;
    while (frame != 0xFFFFFFFFu) {
        if (!readable(frame, 8, ud)) return -3;
        uint32_t handler = read32(frame + 4, ud);
        uint32_t disposition = call_handler(handler, frame, pc, ud);
        if (disposition == 0) return -1;
        if (disposition != 1) return -2;
        frame = read32(frame, ud);
    }
    return 0;
}
#endif
