#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "../android/host/probe_ud.h"

static uint32_t mem[16];
static uint32_t seen_code, seen_pc, calls;
static int readable(uint32_t address, uint32_t size, void *ud) {
    (void)ud; (void)size; return address < 16;
}
static uint32_t read32(uint32_t address, void *ud) { (void)ud; return mem[address]; }
static uint32_t call_handler(uint32_t handler, uint32_t frame, uint32_t pc, void *ud) {
    (void)handler; (void)frame; (void)ud;
    uint32_t *code = ud;
    seen_code = *code; seen_pc = pc; calls++;
    return mem[8];
}
static int fail;
static void expect(const char *name, int got, int want) {
    if (got != want) { printf("FAIL %s got %d want %d\n", name, got, want); fail = 1; }
}
int main(void) {
    uint32_t code = 0;
    memset(mem, 0, sizeof mem);
    mem[0] = 0xFFFFFFFFu; mem[4] = 0x1111; mem[8] = 1;
    expect("uncaught", ut3_seh_ud_walk(0, readable, read32, call_handler, 0x015A39D3u, &code, &code), 0);
    expect("code", (int)code, (int)0xC000001Du);
    expect("seen", (int)seen_code, (int)0xC000001Du);
    expect("pc", (int)seen_pc, (int)0x015A39D3);
    mem[8] = 0;
    expect("continue", ut3_seh_ud_walk(0, readable, read32, call_handler, 0x015A39D3u, &code, &code), -1);
    mem[8] = 3;
    expect("other", ut3_seh_ud_walk(0, readable, read32, call_handler, 0x015A39D3u, &code, &code), -2);
    expect("broken", ut3_seh_ud_walk(99, readable, read32, call_handler, 0x015A39D3u, &code, &code), -3);
    if (!fail) printf("PASS probe calls=%u code=%08x\n", calls, code);
    return fail;
}
