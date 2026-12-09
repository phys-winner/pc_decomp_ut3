import json, subprocess, sys, time
from pathlib import Path
root=Path.cwd(); out=root/'build/relay-20261202'
tests=sorted((root/'tests').glob('test_rhi_*.py'))+[root/'tests'/f'{n}.py' for n in ('test_render_wakeups','test_vk_retain_depth','test_bink_audio_buffering','test_guest_hot','test_guest_terrain','test_physx_sweep')]
results=[]
for test in tests:
    row={'suite':test.stem,'attempts':[]}
    modes=['WSL','WSL']
    for i,mode in enumerate(modes,1):
        cmd=['wsl','--cd','/mnt/e/static_recompilation/ut3','--exec','python3','-B',f'tests/{test.name}'] if mode=='WSL' else [sys.executable,'-X','utf8','-B',str(test)]
        start=time.monotonic()
        p=subprocess.run(cmd,cwd=root,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        content=p.stdout.decode('utf-8',errors='replace').replace('\x00','')
        log=f'port10-{test.stem}-{mode.lower()}-{i}.log'; (out/log).write_text(content,encoding='utf-8')
        row['attempts'].append({'mode':mode,'exit':p.returncode,'seconds':time.monotonic()-start,'log':log})
        if p.returncode==0: break
        blocked=any(x in content for x in ('FileNotFoundError','WinError','host_environment','Windows','Failed to attach disk','WSL_E_'))
        if mode=='WSL' and blocked and i==1: modes[1]='Windows'
    row.update(status='PASS' if p.returncode==0 else 'FAIL',mode=mode)
    if p.returncode: row['first_error_lines']=content.splitlines()[:25]; row['last_error_lines']=content.splitlines()[-25:]
    results.append(row)
    (out/'port10-suites.json').write_text(json.dumps(results,indent=2),encoding='utf-8')
    print(f'{test.stem}: {row["status"]} / {mode}',flush=True)
