"""Frozen-package evaluation; identical fresh maps and both sides for all rivals."""
from concurrent.futures import ThreadPoolExecutor,as_completed
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

BOT=Path(__file__).resolve().parents[1]
ROOT=BOT.parents[1]
sys.path.insert(0,str(BOT))
from build import SOURCES

RIVALS={
    'a2':'team/test_submission_a2.zip',
    'v8':'team/v8_garrison_20260928_004948.zip',
    'bot3':'out/codex_bot3',
    'a1':'team/test_submission_a1.zip',
    'codex':'out/codex_bot',
    'bot2':'out/codex_bot2',
    'v2':'team/v2_squads_20260927_160201.zip',
}

def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()

if __name__=='__main__':
    package=BOT/'codex_bot4.zip';frozen=sha(package)
    manifest={'seeds':'400-409','swap':True,'workers':2,
              'package_sha256':frozen,'sources':{n:sha(BOT/n) for n in SOURCES},
              'rivals':{n:{'path':p,'sha256':sha(ROOT/p) if (ROOT/p).is_file() else
                                    {str(f.relative_to(ROOT/p)):sha(f) for f in (ROOT/p).glob('*.py')}} for n,p in RIVALS.items()}}
    (BOT/'reports/final-manifest.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2)+'\n')
    env=dict(os.environ,PYTHONDONTWRITEBYTECODE='1')
    def run(name,path):
        assert sha(package)==frozen
        args=[sys.executable,'dev_tools/battle.py',str(package.relative_to(ROOT)),path,
              '--seeds','400-409','--swap','--json',f'out/codex_bot4/reports/final-{name}.json']
        if name in ('a2','v8','v2','bot3'):
            args+=['--replay',f'out/codex_bot4/replays/final-{name}']
        with (BOT/f'reports/final-{name}.log').open('w') as log:
            result=subprocess.run(args,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT)
        assert result.returncode==0,(name,result.returncode)
        data=json.loads((BOT/f'reports/final-{name}.json').read_text())
        return name,data['summary']
    with ThreadPoolExecutor(max_workers=2) as executor:
        futures=[executor.submit(run,n,p) for n,p in RIVALS.items()]
        for future in as_completed(futures):
            print(json.dumps(future.result(),ensure_ascii=False),flush=True)
    assert sha(package)==frozen
    assert all(sha(BOT/n)==h for n,h in manifest['sources'].items())
    print('Frozen package unchanged throughout the league.',flush=True)
