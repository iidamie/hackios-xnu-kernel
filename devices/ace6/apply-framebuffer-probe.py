import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess

HERE=Path(__file__).resolve().parent
sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
parser=argparse.ArgumentParser();parser.add_argument('--tree',type=Path,required=True)
args=parser.parse_args();tree=args.tree.resolve()
manifest=json.loads((HERE/'patches/framebuffer-probe.json').read_text())
patch=HERE/'patches/framebuffer-probe.patch';inc=HERE/'Ace6FramebufferProbe.inc'
if sha(patch)!=manifest['patch_sha256'] or sha(inc)!=manifest['new_file']['source_sha256']:
    raise SystemExit('Probe patch/source digest differs from reviewed manifest')
if subprocess.check_output(['git','-C',str(tree),'rev-parse','HEAD'],text=True).strip()!=manifest['xnu_base_revision']:
    raise SystemExit('Unexpected XNU revision')
before=all(sha(tree/name)==row['before_sha256'] for name,row in manifest['files'].items())
after=all(sha(tree/name)==row['after_sha256'] for name,row in manifest['files'].items())
target=tree/manifest['new_file']['path']
if after:
    if not target.exists() or sha(target)!=manifest['new_file']['source_sha256']:raise SystemExit('Probe include differs')
    print('Framebuffer probe already applied; exact output hashes verified.')
elif before:
    if target.exists():raise SystemExit('Unexpected existing probe include')
    subprocess.run(['git','-C',str(tree),'apply','--check',str(patch)],check=True)
    subprocess.run(['git','-C',str(tree),'apply',str(patch)],check=True)
    shutil.copyfile(inc,target)
    if not all(sha(tree/name)==row['after_sha256'] for name,row in manifest['files'].items()):raise SystemExit('Output digest mismatch')
    print('Framebuffer probe applied; exact output hashes verified.')
else:raise SystemExit('Mixed or unknown inputs; refusing partial/fuzzy patch')
