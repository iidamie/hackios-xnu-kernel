#!/usr/bin/env python3
"""Apply the Ace 6 bounded-startup patch to the exact previously built tree."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
def sha(data): return hashlib.sha256(data).hexdigest()

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--tree', type=Path, required=True)
    args = ap.parse_args()
    tree = args.tree.resolve()
    patch = HERE / 'patches/early-startup-checkpoints.patch'
    manifest = json.loads((HERE / 'patches/early-startup-checkpoints.json').read_text())
    if sha(patch.read_bytes()) != manifest['patch_sha256']:
        raise SystemExit('Patch digest differs from reviewed manifest')
    revision = subprocess.check_output(['git', '-C', str(tree), 'rev-parse', 'HEAD'], text=True).strip()
    if revision != manifest['xnu_base_revision']:
        raise SystemExit('Unexpected XNU baseline')
    current = {name: sha((tree / name).read_bytes()) for name in manifest['files']}
    before = all(current[name] == record['before_sha256'] for name, record in manifest['files'].items())
    after = all(current[name] == record['after_sha256'] for name, record in manifest['files'].items())
    if after:
        print('Ace6 early-startup patch already applied; exact hashes verified')
        return
    if not before:
        raise SystemExit('Sources differ from reviewed input; refusing partial or fuzzy patch')
    subprocess.run(['git', '-C', str(tree), 'apply', '--check', str(patch)], check=True)
    subprocess.run(['git', '-C', str(tree), 'apply', str(patch)], check=True)
    for name, record in manifest['files'].items():
        if sha((tree / name).read_bytes()) != record['after_sha256']:
            raise SystemExit('Patched source hash differs: ' + name)
    print('Ace6 early-startup patch applied; all output hashes verified')

if __name__ == '__main__': main()
