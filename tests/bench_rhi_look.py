"""Time production registry/setter/packer code; run before and after LOOK changes.

No device or GPU is involved. 4096 queries, 4096 buffers and 2048 immutable
samplers model an aligned guest allocator; polling repeats 1950 times/query.
Report the median of five host trials, with separate sequential and page-stride
registry access. Times include call/loop overhead, not guest or driver work.
"""
from pathlib import Path
import argparse
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--before', type=Path, help='snapshot directory containing the pre-change host sources')
parser.add_argument('--stride', type=int, default=64, help='guest allocator address stride; 4096 stresses alignment')
parser.add_argument('--cases', default='0,1,2,3,4,5,6,7,8,9', help='comma-separated case numbers')
args = parser.parse_args()
if hasattr(os, 'sched_getaffinity'):
    cpu = min(os.sched_getaffinity(0))
    os.sched_setaffinity(0, {cpu})
    print(f'Pinned host CPU {cpu}; monotonic wall clock; 5 trials/case, median.', flush=True)
inputs = [('after', ROOT / 'android/host')]
if args.before:
    inputs.insert(0, ('before', args.before.resolve()))
with tempfile.TemporaryDirectory(prefix='ut3-look-bench-') as tmp:
    binaries = []
    for label, host in inputs:
        device = (host / 'd3d9_device.c').read_text()
        setter = device[device.index('uint32_t d3d_set_constants('):device.index('/* Both guest COM')]
        shader = (host / 'd3d9_shader.c').read_text()
        pack = shader[shader.index('static void pack('):shader.index('/* Uploads the vec4')]
        source = (ROOT / 'tests/bench_rhi_look.c').read_text()
        if 'rhi_query_borrow(' not in (host / 'rhi_context.h').read_text():
            source = '#define rhi_query_borrow rhi_query_find\n' + source
        source = source.replace('/* SETTER */', setter).replace('/* PACK */', pack)
        c, binary = Path(tmp) / (label + '.c'), Path(tmp) / label
        c.write_text(source)
        subprocess.run(['cc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                        '-pthread', '-I' + str(host), str(c), str(host / 'rhi_context.c'),
                        '-o', str(binary)], check=True)
        binaries.append((label, binary))
    for case in map(int, args.cases.split(',')):
        for label, binary in binaries:
            print(label + ': ', end='', flush=True)
            subprocess.run([str(binary), str(case), str(args.stride)], check=True, timeout=120)
