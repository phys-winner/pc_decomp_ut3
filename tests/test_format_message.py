"""FormatMessageA must match the port16 body. FormatMessageW is that text in UTF-16.

The port16 function is compiled next to the current kernel32.c body. Flags
0x1000 and 0x1100 compare return value, last error, and written bytes.
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SRC = (ROOT / "android/host/kernel32.c").read_text(encoding="utf-8")
start = SRC.index("WINAPI_EXPORT(K32, FormatMessageA, 7)")
end = SRC.index("/* ------------------------------------------------------------- process */", start)
body = SRC[start:end]
if "Error %u.\\r\\n" not in body or "FormatMessageW" not in body or "Win32 error" in body:
    raise SystemExit("FormatMessage body is not the port16 text plus UTF-16 W")

fixture = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static unsigned char memory[1 << 20];
static unsigned char saved[1 << 20];
static uint32_t g_esp, g_eax, last_error, last_alloc, last_heap, freed_block, freed_heap;
static uint32_t heap_next = 0x80000;
#define MEM8(a) (*(uint8_t *)(memory + (uint32_t)(a)))
#define MEM16(a) (*(uint16_t *)(memory + (uint32_t)(a)))
#define MEM32(a) (*(uint32_t *)(memory + (uint32_t)(a)))
#define ARG(i) MEM32(g_esp + 4u + 4u * (uint32_t)(i))
#define ERROR_INSUFFICIENT_BUFFER_ 122u
#define WINAPI_EXPORT(dll, name, nargs) \
    static uint32_t name##_impl(void); \
    void name##_entry(void) { uint32_t _r = name##_impl(); g_eax = _r; g_esp += 4u + 4u * (nargs); } \
    static uint32_t name##_impl(void)
uint32_t void_process_heap(void) { return 1; }
uint32_t void_heap_alloc(uint32_t heap, uint32_t size, int zero)
{
    last_heap = heap;
    last_alloc = size;
    if (heap_next + size >= sizeof memory) return 0;
    uint32_t block = heap_next;
    heap_next += (size + 15u) & ~15u;
    if (zero) memset(memory + block, 0, size);
    return block;
}
int void_heap_free(uint32_t heap, uint32_t block) { freed_heap = heap; freed_block = block; return 1; }
void void_set_last_error(uint32_t error) { last_error = error; }
uint32_t void_utf8_to_ga(const char *text, uint32_t dst, uint32_t cap)
{
    uint32_t count = 0;
    while (text[count]) ++count;
    if (count + 1u > cap) return count + 1u;
    memcpy(memory + dst, text, count + 1u);
    return count;
}
uint32_t void_utf8_to_gw(const char *text, uint32_t dst, uint32_t cap)
{
    uint32_t count = 0;
    while (text[count]) ++count;
    if (count + 1u > cap) return count + 1u;
    for (uint32_t i = 0; i < count; ++i) MEM16(dst + 2u * i) = (uint8_t)text[i];
    MEM16(dst + 2u * count) = 0;
    return count;
}

/* The port16 FormatMessageA body, unchanged. */
static uint32_t port16_format_message_a(void)
{
    uint32_t flags = ARG(0), id = ARG(2), out = ARG(4), size = ARG(5);
    char text[128];
    snprintf(text, sizeof text, "Error %u.\r\n", id);
    uint32_t need = (uint32_t)strlen(text) + 1;
    if (flags & 0x100u) {
        uint32_t block = void_heap_alloc(void_process_heap(), need > size ? need : size, 1);
        void_utf8_to_ga(text, block, need);
        MEM32(out) = block;
        return need - 1;
    }
    if (size < need) { void_set_last_error(ERROR_INSUFFICIENT_BUFFER_); return 0; }
    return void_utf8_to_ga(text, out, size);
}

/* BODY */

static void setup(uint32_t flags, uint32_t id, uint32_t buffer, uint32_t size)
{
    uint32_t sp = 0x10000;
    memset(memory, 0, sizeof memory);
    memset(memory + buffer, 0xA5, 64);
    MEM32(sp) = 0xDEAD0000u;
    MEM32(sp + 4) = flags;
    MEM32(sp + 8) = 0;
    MEM32(sp + 12) = id;
    MEM32(sp + 16) = 0x400u;
    MEM32(sp + 20) = buffer;
    MEM32(sp + 24) = size;
    MEM32(sp + 28) = 0;
    g_esp = sp;
    heap_next = 0x80000;
    last_error = 0;
    last_alloc = 0;
    last_heap = 0;
}

static void expect_wide(uint32_t addr, const char *text)
{
    uint32_t count = 0;
    while (text[count]) {
        assert(MEM16(addr + 2u * count) == (uint8_t)text[count]);
        ++count;
    }
    assert(MEM16(addr + 2u * count) == 0);
}

int main(void)
{
    const uint32_t ids[] = {0x7Eu, 0u, 1u, 50u, 122u, 0xFFFFFFFFu};
    const uint32_t flags[] = {0x1000u, 0x1100u, 0x100u, 0u, 0x400u, 0x1500u};
    const uint32_t sizes[] = {0x400u, 64u, 13u, 12u, 8u, 4u, 0u};
    for (unsigned fi = 0; fi < 6; ++fi) {
        for (unsigned ii = 0; ii < 6; ++ii) {
            for (unsigned si = 0; si < 7; ++si) {
                setup(flags[fi], ids[ii], 0x20000u, sizes[si]);
                uint32_t old_eax = port16_format_message_a();
                uint32_t old_err = last_error, old_alloc = last_alloc, old_heap = last_heap;
                memcpy(saved, memory, sizeof memory);
                setup(flags[fi], ids[ii], 0x20000u, sizes[si]);
                FormatMessageA_entry();
                assert(g_esp == 0x10000u + 32u);
                assert(g_eax == old_eax && last_error == old_err);
                assert(last_alloc == old_alloc && last_heap == old_heap);
                assert(memcmp(memory, saved, sizeof memory) == 0);
            }
        }
    }
    /* Pinned bytes for the crash id, both flag values the task names. */
    const char exact[] = "Error 126.\r\n";
    assert(sizeof exact == 13);
    setup(0x1000u, 0x7Eu, 0x20000u, 0x400u);
    FormatMessageA_entry();
    assert(g_eax == 12 && g_esp == 0x10020u);
    assert(memcmp(memory + 0x20000u, exact, 13) == 0);
    setup(0x1100u, 0x7Eu, 0x30000u, 0u);
    FormatMessageA_entry();
    assert(g_eax == 12 && last_alloc == 13 && last_heap == 1);
    assert(memcmp(memory + MEM32(0x30000u), exact, 13) == 0);

    setup(0x1000u, 0x7Eu, 0x20000u, 0x400u);
    FormatMessageW_entry();
    assert(g_eax == 12 && g_esp == 0x10020u);
    expect_wide(0x20000u, exact);
    setup(0x1000u, 0x7Eu, 0x20000u, 4u);
    memset(memory + 0x20000u, 0xA5, 16);
    FormatMessageW_entry();
    assert(g_eax == 0 && last_error == ERROR_INSUFFICIENT_BUFFER_);
    assert(memory[0x20000] == 0xA5);
    setup(0x1100u, 0x7Eu, 0x30000u, 0u);
    FormatMessageW_entry();
    assert(g_eax == 12 && last_heap == 1 && last_alloc == 26);
    uint32_t block = MEM32(0x30000u);
    expect_wide(block, exact);
    assert(void_heap_free(void_process_heap(), block) == 1);
    assert(freed_heap == 1 && freed_block == block);
    setup(0x1100u, 0x7Eu, 0x30000u, 64u);
    FormatMessageW_entry();
    assert(g_eax == 12 && last_alloc == 128 && last_heap == 1);
    expect_wide(MEM32(0x30000u), exact);
    puts("FormatMessageA matches port16 for 0x1000 and 0x1100; FormatMessageW UTF-16 PASS");
    return 0;
}
'''
fixture = fixture.replace("/* BODY */", body)
with tempfile.TemporaryDirectory(prefix="ut3-fslx2-fmt-") as tmp:
    path = Path(tmp) / "fmt.c"
    path.write_text(fixture, encoding="utf-8")
    binary = Path(tmp) / "fmt"
    subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-O2",
                    str(path), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
