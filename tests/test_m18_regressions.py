"""Prove each M18 regression with a targeted product-code mutation."""
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
host = root / 'android/host'
output = root / 'build/m18-regressions'
output.mkdir(parents=True, exist_ok=True)

# Each entry reintroduces one product defect and names the assertion that must catch it.
mutations = {
    1: ('rhi_postfx.inc', 'if(pmin[0]<-1.f-1.f/bb->width-.00001f || pmin[0]>-1.f ||\n        pmax[0]<1.f-1.f/bb->width-short_x || pmax[0]>1.f ||\n        pmin[1]<-1.f || pmin[1]>-1.f+1.f/bb->height+short_y ||\n        pmax[1]<1.f || pmax[1]>1.f+1.f/bb->height+.00001f)\n        return rhi_postfx_rejected(d,up,choices,"geometry");', 'if(0) return rhi_postfx_rejected(d,up,choices,"geometry");', '!rhi_postfx_draw_record(&device,&record.up,sizeof record,3)'),
    11: ('rhi_postfx.inc', 'if(s->rs[174] && (s->scissor[0]', 'if(0 && s->rs[174] && (s->scissor[0]', '!rhi_postfx_draw_record(&device,&record.up,sizeof record,3)'),
    12: ('rhi_postfx.inc', 'if(!rhi_postfx_scene_shader(s->ps))', 'if(0 && !rhi_postfx_scene_shader(s->ps))', '!rhi_postfx_draw_record(&device,&record.up,sizeof record,3)'),
    13: ('rhi_postfx.inc', 's->rs[168]!=15', '0', '!rhi_postfx_plan(&device,&record.up,sizeof record,3,&plan)'),
    14: ('rhi_postfx.inc', 'if(s->rs[22]<1 || s->rs[22]>3 || (s->rs[22]==2 && area<0) || (s->rs[22]==3 && area>0))', 'if(0)', '!rhi_postfx_plan(&device,&record.up,sizeof record,3,&plan)'),
    15: ('rhi_postfx.inc', 'if(!rhi_postfx_identity_vs(s->vs))', 'if(0 && !rhi_postfx_identity_vs(s->vs))', '!rhi_postfx_plan(&device,&record.up,sizeof record,3,&plan)'),
    16: ('rhi_postfx.inc', 's->rs[15] ||', '0 ||', '!rhi_postfx_plan(&device,&record.up,sizeof record,3,&plan)'),
    4: ('rhi_postfx.inc', 'if(mismatch)rhi_postfx_event(RHI_POSTFX_MISMATCH,1);', 'if(0 && mismatch)rhi_postfx_event(RHI_POSTFX_MISMATCH,1);', 'counts[RHI_POSTFX_MISMATCH]==old+1'),
    41: ('rhi_postfx.inc', 'd->st.textures[0]!=source ||', '0 ||', 'counts[RHI_POSTFX_MISMATCH]==old+1'),
    42: ('rhi_postfx.inc', 'rhi_fx_qa.observed!=(legacy_expected?rhi_fx_qa.plan.count:0)', '0', 'counts[RHI_POSTFX_MISMATCH]==old+1'),
    43: ('rhi_postfx.inc', 'rhi_fx_qa.geometry!=rhi_postfx_geometry_hash(', '0 && rhi_fx_qa.geometry!=rhi_postfx_geometry_hash(', 'counts[RHI_POSTFX_MISMATCH]==old+1'),
    44: ('rhi_postfx.inc', 'unsigned shader=p->pass[n];', 'unsigned shader=p->pass[n]?p->pass[n]:1;', 'issues[1].shader==0'),
    45: ('rhi_postfx.inc', 'd3d_rt_call(rhi_postfx_check_enqueued,&expected,sizeof expected);', '(void)expected;', 'queued==1'),
    # A complete rectangle a little smaller than the target is no partial coverage: its rejection is a mismatch.
    46: ('rhi_postfx.inc', 'float bounds=(hi[0]-lo[0])*(hi[1]-lo[1]);', 'float bounds=4.f;', 'counts[RHI_POSTFX_MISMATCH]==old+1'),
    51: ('postfx.c', 'if(rhi_postfx_frame_pending)rhi_postfx_present(device);', 'rhi_postfx_present(device);', '!lifecycle_spies'),
    3: ('rhi_up.inc', 'count > 6 || span->first_vertex ||', 'count > 6 ||', 'compat_calls==old && backend_calls==calls+1'),
    5: ('rhi_up.inc', '(a->primitive == 4 || a->primitive == 5) && a->primitives == 2 ? rhi_postfx_choices() : 0', 'rhi_postfx_choices()', 'postfx_choice_reads==reads'),
}
cases = [(n, 'postfx') for n in (1, 11, 12, 13, 14, 15, 16, 17, 2, 4, 41, 42, 43, 44, 45, 46, 51)]
cases += [(3, 'up'), (5, 'up')]


def run(case, fixture, stage, env):
    log = f'M18-regression-{case}-{stage}.log'
    p = subprocess.run([sys.executable, '-B', f'tests/test_rhi_{fixture}.py'], cwd=root,
                       env=env, capture_output=True, text=True, timeout=120)
    (output / log).write_text(p.stdout + p.stderr)
    return p, log


def check(item):
    case, fixture = item
    results = []
    env = dict(os.environ, M18_CASE=str(case))
    fixed, fixed_log = run(case, fixture, 'fixed', env)
    assert fixed.returncode == 0, f'{case} fixed run failed; see {fixed_log}: {fixed.stderr}'
    results.append(dict(case=case, fixture=fixture, stage='fixed', exit=fixed.returncode, log=fixed_log))
    if case in (2, 17):
        print(f'{case} fixed: PASS (parity case; no historical defect)', flush=True)
        return results
    name, old, new, assertion = mutations[case]
    with tempfile.TemporaryDirectory(prefix=f'ut3-m18-{case}-') as tmp:
        scratch = Path(tmp) / 'host'
        shutil.copytree(host, scratch)
        target = scratch / name
        text = target.read_text()
        assert text.count(old) == 1, f'case {case}: mutation text must occur once in {name}: {old!r}'
        target.write_text(text.replace(old, new, 1))
        run_env = dict(env)
        run_env['POSTFX_HOST' if fixture == 'postfx' else 'RHI_UP_HOST'] = str(scratch)
        mutated, log = run(case, fixture, 'mutated', run_env)
        results.append(dict(case=case, fixture=fixture, stage='mutated', exit=mutated.returncode,
                            log=log, mutation=f'{name}: {old} -> {new}', assertion=assertion))
        assert mutated.returncode != 0, f'case {case} mutation unexpectedly passed; see {log}'
        assert 'Assertion' in mutated.stderr and assertion in mutated.stderr, \
            f'case {case} did not abort on its assertion {assertion!r}; see {log}: {mutated.stderr}'
        print(f'{case} mutation: detected by {assertion}', flush=True)
    return results


# The cases are independent processes with their own folders.
with ThreadPoolExecutor(4) as pool:
    results = [entry for entries in pool.map(check, cases) for entry in entries]
(output / 'M18-regressions.json').write_text(json.dumps(results, indent=2) + '\n')
print('PASS: M18 fixed cases and targeted mutation detections', flush=True)
