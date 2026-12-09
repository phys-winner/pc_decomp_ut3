"""Run the NDK fixture's main in Unicorn, hooking only host libc boundaries.

All terrain, height, NEON, flag and checked-compare instructions execute as
compiled ARM64. Memory helpers are host copies; stdio and environment are an
in-memory guest-hot file and exact-mode string. No Android device is used.
"""
import re
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM64, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_INTR, UC_HOOK_MEM_INVALID
from unicorn import arm64_const as arm


def run(binary):
    vm = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    symbols = {}
    pages = set()
    with binary.open("rb") as stream:
        elf = ELFFile(stream)
        for segment in elf.iter_segments():
            if segment["p_type"] != "PT_LOAD":
                continue
            start = segment["p_vaddr"]
            for page in range(start & ~4095, (start + segment["p_memsz"] + 4095) & ~4095, 4096):
                if page not in pages:
                    vm.mem_map(page, 4096)
                    pages.add(page)
            vm.mem_write(start, segment.data())
        for symbol in elf.get_section_by_name(".symtab").iter_symbols():
            if symbol["st_value"]:
                symbols[symbol.name] = symbol["st_value"]
    base = 0x2000000000
    vm.mem_map(base + 0x100000, 0x180000)
    vm.mem_map(base + 0x1700000, 0x700000)
    vm.mem_map(0x7100000000, 0x100000)
    stop = 0x7200000000
    vm.mem_map(stop, 0x10000)
    vm.mem_write(stop + 0x1000, b"exact\0")
    vm.reg_write(arm.UC_ARM64_REG_SP, 0x71000FF000)
    vm.reg_write(arm.UC_ARM64_REG_LR, stop)
    vm.reg_write(arm.UC_ARM64_REG_CPACR_EL1, 3 << 20)
    output = []
    state = {"files": {}, "handles": {}, "exact": False}

    def cstring(pointer):
        return bytes(vm.mem_read(pointer, 768)).split(b"\0", 1)[0].decode("utf-8", errors="replace")

    def handle(name):
        args = [vm.reg_read(getattr(arm, "UC_ARM64_REG_X" + str(i))) for i in range(8)]
        if name in ("memcpy", "memmove"):
            vm.mem_write(args[0], bytes(vm.mem_read(args[1], args[2])))
            result = args[0]
        elif name == "memset":
            vm.mem_write(args[0], bytes([args[1] & 255]) * args[2])
            result = args[0]
        elif name in ("memcmp", "bcmp"):
            a, b = bytes(vm.mem_read(args[0], args[2])), bytes(vm.mem_read(args[1], args[2]))
            result = int(a > b) - int(a < b)
        elif name == "mmap":
            result = args[0]  # The two fixed fixture arenas were mapped above.
        elif name == "fopen":
            path = cstring(args[0]).removeprefix("./")
            if cstring(args[1]).startswith("w"):
                state["files"][path] = -1
            result = stop + 0x2000 + 16 * len(state["handles"]) if path in state["files"] else 0
            if result:
                state["handles"][result] = path
        elif name in ("fputc", "putc"):
            state["files"][state["handles"][args[1]]] = args[0] & 255
            result = args[0]
        elif name in ("fgetc", "getc"):
            result = state["files"][state["handles"][args[0]]]
        elif name == "remove":
            path = cstring(args[0]).removeprefix("./")
            result = 0 if state["files"].pop(path, None) is not None else -1
        elif name == "fclose":
            result = 0
        elif name == "getenv":
            assert cstring(args[0]) == "UT3_EXECUTION_MODE"
            result = stop + 0x1000 if state["exact"] else 0
        elif name == "setenv":
            assert cstring(args[0]) == "UT3_EXECUTION_MODE"
            state["exact"] = cstring(args[1]) == "exact"
            result = 0
        elif name in ("printf", "fprintf"):
            offset = int(name == "fprintf")
            fmt = cstring(args[offset])
            count = len(re.findall(r"%(?!%)[^a-zA-Z]*[a-zA-Z]+", fmt))
            fmt = fmt.replace("%llu", "%d").replace("%u", "%d")
            output.append(fmt % tuple(args[offset + 1:offset + 1 + count]))
            result = 0
        elif name == "puts":
            output.append(cstring(args[0]) + "\n")
            result = 0
        elif name == "strcmp":
            a, b = cstring(args[0]), cstring(args[1])
            result = int(a > b) - int(a < b)
        elif name == "snprintf":
            fmt = cstring(args[2])
            assert fmt in ("%s/guest-hot", "%s/%s")
            value = (cstring(args[3]) + "/" + ("guest-hot" if fmt == "%s/guest-hot" else cstring(args[4]))).encode()
            vm.mem_write(args[0], value[:args[1] - 1] + b"\0")
            result = len(value)
        elif name == "__assert2":
            raise AssertionError(f"ARM64 assert {cstring(args[0])}:{args[1]} {cstring(args[3])}\n" + "".join(output))
        else:
            raise AssertionError("Unexpected ARM64 libc boundary " + name + "\n" + "".join(output))
        vm.reg_write(arm.UC_ARM64_REG_X0, result & ((1 << 64) - 1))
        vm.reg_write(arm.UC_ARM64_REG_PC, vm.reg_read(arm.UC_ARM64_REG_LR))

    for name in ("memcpy", "memmove", "memset", "memcmp", "bcmp", "mmap", "fopen", "fputc", "putc",
                 "fgetc", "getc", "fclose", "getenv", "setenv", "printf", "fprintf", "puts", "strcmp",
                 "snprintf", "remove", "__assert2", "abort", "__stack_chk_fail"):
        if name in symbols:
            def callback(machine, address, size, data, name=name):
                handle(name)
            vm.hook_add(UC_HOOK_CODE, callback, begin=symbols[name], end=symbols[name])

    def syscall(machine, number, data):
        raise AssertionError(f"Unexpected ARM64 syscall {machine.reg_read(arm.UC_ARM64_REG_X8)}")
    vm.hook_add(UC_HOOK_INTR, syscall)
    def invalid(machine, access, address, size, value, data):
        pc = machine.reg_read(arm.UC_ARM64_REG_PC)
        nearest = sorted(((value, key) for key, value in symbols.items() if value <= pc), reverse=True)[:1]
        raise AssertionError(f"ARM64 unmapped {address:X} at PC {pc:X}, {nearest}\n" + "".join(output))
    vm.hook_add(UC_HOOK_MEM_INVALID, invalid)
    try:
        vm.emu_start(symbols["main"], stop, timeout=300_000_000)
    except Exception as error:
        pc = vm.reg_read(arm.UC_ARM64_REG_PC)
        nearest = sorted(((value, key) for key, value in symbols.items() if value <= pc), reverse=True)[:1]
        raise AssertionError(f"ARM64 PC {pc:X}, {nearest}, SP {vm.reg_read(arm.UC_ARM64_REG_SP):X}, X0 {vm.reg_read(arm.UC_ARM64_REG_X0):X}\n" + "".join(output)) from error
    assert vm.reg_read(arm.UC_ARM64_REG_PC) == stop, "ARM64 fixture timed out"
    assert vm.reg_read(arm.UC_ARM64_REG_X0) == 0
    assert int.from_bytes(vm.mem_read(symbols["comparisons"], 4), "little") == 486
    assert int.from_bytes(vm.mem_read(symbols["terrain_mismatches"], 8), "little") == 1
    return "".join(output) + "PASS compiled ARM64 NEON and complete terrain fixture under Unicorn (timing omitted)\n"
