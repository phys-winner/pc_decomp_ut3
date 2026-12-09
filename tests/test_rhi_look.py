"""Exercise production LOOK caches across relocation, retirement and alias reuse."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='ut3-look-test-') as tmp:
    binary, source = Path(tmp) / 'test', Path(tmp) / 'test.c'
    native = (ROOT / 'android/host/rhi_native.inc').read_text()
    adapter = native[native.index('static inline int rhi_native_context_matches('):native.index('extern void sub_01592A90')]
    source.write_text((ROOT / 'tests/test_rhi_look.c').read_text().replace('/* DEVICE */', adapter))
    subprocess.run(['cc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-pthread', '-I' + str(ROOT / 'android/host'),
                    str(source),
                    str(ROOT / 'android/host/rhi_context.c'), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
