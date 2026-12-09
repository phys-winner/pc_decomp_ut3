"""Run BioShock's core-pool regressions against the production UT3 policy."""
import json
from pathlib import Path
import subprocess
import unittest

from tests.host_environment import CLANG, environment
from tests.test_render_thread_cores import function

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build/tests/core-fight"


class CoreFightTest(unittest.TestCase):
    def run_fixture(self, name, production=""):
        OUT.mkdir(parents=True, exist_ok=True)
        source = (ROOT / "tests" / (name + ".c")).read_text(encoding="utf-8")
        source = source.replace("/* PRODUCTION PIN */", "#define __thread __declspec(thread)\n" + production)
        source = source.replace("/* PRODUCTION POOL */", production)
        probe, obj, binary = OUT / (name + ".c"), OUT / (name + ".obj"), OUT / (name + ".exe")
        probe.write_text(source, encoding="utf-8")
        env, linker = environment("x64")
        for command in (
            [str(CLANG), "/nologo", "/O2", "/W4", "/WX", "/D_CRT_SECURE_NO_WARNINGS", "/std:c11",
             "/clang:--target=x86_64-pc-windows-msvc", "/I" + str(ROOT / "tests"),
             "/c", str(probe), "/Fo" + str(obj)],
            [str(linker), "/nologo", str(obj), "/OUT:" + str(binary)],
            [str(binary)],
        ):
            result = subprocess.run(command, cwd=ROOT, env=env, capture_output=True, text=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        print(result.stdout.strip())

    def test_pool_selection_and_fight_window(self):
        self.run_fixture("test_core_fight")

    def test_production_pin_and_baseline_wrappers(self):
        text = (ROOT / "android/host/threads.c").read_text(encoding="utf-8")
        policy = "\n".join(function(text, signature) for signature in (
            "static void core_abandon_locked(void)\n{", "static int core_apply_locked(void)\n{",
            "static void core_pin_guest_thread(void)\n{",
        )).replace("core_pin_guest_thread", "pin_guest_thread")
        baseline = function(text, "static void pin_guest_thread(void)\n{")
        baseline = baseline.replace("pin_guest_thread(void)", "pin_guest_thread_baseline(void)")
        baseline = baseline.replace("core_pin_guest_thread", "pin_guest_thread")
        repin = function(text, "static void repin_guest_thread(void)\n{")
        repin = repin.replace("core_pin_guest_thread", "pin_guest_thread")
        self.run_fixture("test_core_fight_pin", policy + "\n" + baseline + "\n" + repin)

    def test_production_pool_refresh(self):
        text = (ROOT / "android/host/threads.c").read_text(encoding="utf-8")
        production = "\n".join(function(text, signature) for signature in (
            "static void core_mask_text(", "static void core_maintenance(uint64_t now, int learn)\n{",
            "static void core_refresh_once(void)\n{",
        ))
        self.run_fixture("test_core_fight_pool", production)

    def test_hyperos_option_defaults_and_override(self):
        spec = json.loads((ROOT / "android/port.json").read_text(encoding="utf-8"))
        option = next(o for o in spec["options"] if o["key"] == "core_fight")
        self.assertEqual(option["default"], "off")
        self.assertEqual(option["defaultWhen"], [{"os": "hyperos", "value": "auto"}])
        self.assertEqual([o["value"] for o in option["choices"]], ["off", "auto", "pool"])
        # Exercise the launcher's real option resolver, including saved values over the OS default.
        import sys
        sys.path.insert(0, str(ROOT / "android/launcher/tests"))
        import test_large_address_options
        test_large_address_options.check_project(ROOT / "android/launcher")


if __name__ == "__main__":
    unittest.main()
