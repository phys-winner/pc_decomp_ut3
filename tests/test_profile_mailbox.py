"""PC execution of the profile mailbox and fail-closed port console-command audit."""
import importlib.util
import os
from pathlib import Path
import re
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'build/profile-mailbox-tests'
# Explicit exceptions require review; the port currently needs no console commands.
CONSOLE_ALLOWLIST = frozenset()
TOKENS = re.compile(r'"(?:\\.|[^"\\])*"|//[^\n]*|/\*.*?\*/', re.S)


def without_comments(source):
    return TOKENS.sub(lambda m: m[0] if m[0].startswith('"') else ' ', source)


def console_violations(path, source):
    code = without_comments(source)
    # Mask literals too, so examples in text cannot look like script calls.
    code = re.sub(r'"(?:\\.|[^"\\])*"', '""', code)
    return [] if path in CONSOLE_ALLOWLIST else re.findall(r'\bConsoleCommand\s*\(', code, re.I)


def startup_injections(source):
    # Join adjacent/composed literals as well ("-ex" + "ec=").
    literals = re.findall(r'"((?:\\.|[^"\\])*)"', without_comments(source))
    return re.findall(r'-exec\s*=|\bexeccmds\b', ''.join(literals), re.I)


class ProfileMailboxTest(unittest.TestCase):
    def test_production_swap(self):
        OUT.mkdir(parents=True, exist_ok=True)
        spec = importlib.util.spec_from_file_location('profile_host_environment', ROOT / 'tests/host_environment.py')
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        env, linker = module.environment('x64')
        java = Path(os.environ.get('JAVA_HOME', 'C:/Portable/jdk-24.0.1'))
        commands = [
            [str(module.CLANG), '/nologo', '/O2', '/std:c11', '/D_CRT_SECURE_NO_WARNINGS',
             '/clang:--target=x86_64-pc-windows-msvc', '/I' + str(java / 'include'),
             '/I' + str(java / 'include/win32'), '/c', str(ROOT / 'tests/test_touch_profile.c'),
             '/Fo' + str(OUT / 'profile.obj')],
            [str(linker), '/nologo', str(OUT / 'profile.obj'), '/OUT:' + str(OUT / 'profile.exe')],
            [str(OUT / 'profile.exe')],
        ]
        for command in commands:
            result = subprocess.run(command, cwd=ROOT, env=env, capture_output=True, timeout=60)
            self.assertEqual(result.returncode, 0, (result.stdout + result.stderr).decode(errors='replace'))
        (OUT / 'profile.log').write_bytes(result.stdout + result.stderr)
        print(result.stdout.decode().strip())

    def test_no_port_console_commands_or_startup_injection(self):
        for path in (ROOT / 'android/uscript').rglob('*.uc'):
            self.assertFalse(console_violations(path.relative_to(ROOT).as_posix(), path.read_text()), str(path))
        sources = list((ROOT / 'android/host').rglob('*.c'))
        sources += list((ROOT / 'android').rglob('*.java'))
        for path in sources:
            self.assertFalse(startup_injections(path.read_text(encoding='utf-8')), str(path))

    def test_audit_rejects_old_line_in_memory(self):
        path = 'android/uscript/AndroidPort/Classes/AndroidPortViewportClient.uc'
        source = (ROOT / path).read_text()
        old = 'ConsoleCommand("set OnlineSubsystemGameSpy LocalProfileName" @ SavedName);'
        mutated = source.replace('PortProfileCommand = 1;', old)
        self.assertNotEqual(mutated, source)
        self.assertTrue(console_violations(path, mutated))
        for command in ('set', 'setnopec', 'show', 'editdefault', 'editobject', 'editactor', 'arbitrary'):
            self.assertTrue(console_violations(path, 'cOnSoLeCoMmAnD /* gap */ ("' + command + ' x");'))
        self.assertFalse(console_violations(path, '// ConsoleCommand("set x");\n/* ConsoleCommand("show"); */'))
        for injection in ('"-exec=commands.txt"', '"ExecCmds=set x"', '"-ex" + "ec=x"'):
            self.assertTrue(startup_injections(injection))
        print('PASS console audit rejects original SET line (in-memory mutation), all tainting verbs and startup injection')


if __name__ == '__main__':
    unittest.main()
