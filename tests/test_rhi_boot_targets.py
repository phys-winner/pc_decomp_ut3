"""Builder hooks for 0158D870, 0158BC90 and 0158CD20. Temp copy only; no build."""
import importlib.util
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

def live_root():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')

spec = importlib.util.spec_from_file_location('build_android_sl5', ROOT / 'tools/build_android.py')
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)
for name in ('sub_0158D870', 'sub_0158BC90', 'sub_0158CD20'):
    assert name in mod.UE3_NATIVE_TARGETS
    assert name in mod.WRAPS

gen = live_root() / 'generated/ut3'
with tempfile.TemporaryDirectory(prefix='ut3-sl5-targets-') as tmp:
    unit_path = Path(tmp) / 'functions_0692.c'
    other_path = Path(tmp) / 'functions_0693.c'
    unit_path.write_bytes((gen / 'functions_0692.c').read_bytes())
    other_path.write_bytes((gen / 'functions_0693.c').read_bytes())
    unit = unit_path.read_text(encoding='utf-8', errors='replace')
    copied = other_path.read_text(encoding='utf-8', errors='replace')
rewritten, count = mod.native_same_unit_calls(unit)
assert count >= 2
assert rewritten.count('RECOMP_CALL(__wrap_sub_0158D870)') == 1
assert rewritten.count('RECOMP_CALL(__wrap_sub_0158CD20)') == 1
assert 'RECOMP_CALL(sub_0158D870)' not in rewritten
assert 'RECOMP_CALL(sub_0158CD20)' not in rewritten
assert 'RECOMP_CALL(__wrap_sub_0158BC90)' not in rewritten
rewritten3, count3 = mod.native_same_unit_calls(copied)
assert count3 == 0 and rewritten3 == copied
assert copied.count('RECOMP_CALL(sub_0158BC90)') == 4
assert '__wrap_sub_0158BC90' not in copied
print('SL5 builder targets: same-TU rewrite of 0158D870 and 0158CD20, four --wrap 0158BC90 calls')
