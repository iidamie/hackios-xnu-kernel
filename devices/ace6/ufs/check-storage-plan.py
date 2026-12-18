#!/usr/bin/env python3
"""Check saved PLQ110 backups and simulate a 32 GiB layout. No device access."""
import argparse
from contextlib import redirect_stdout
import hashlib
import io
import json
from pathlib import Path
import runpy
import struct
import subprocess
import sys
import tempfile

REF = Path(__file__).resolve().parents[4] / 'references'
CARVE = REF / 'k90-kernel/tools/userdata-dual-carve.py'
INSPECT = REF / 'plq110-direct/tools/ace6/mac/local/gpt_inspect.py'
BS = 4096
CUT = (32 << 30) // BS


def require(ok, message):
    if not ok:
        raise ValueError(message)


def simulate(folder):
    manifest = json.loads((folder / 'manifest.json').read_text())
    names = [f'lun{lun}-gpt-{end}.bin' for lun in (0, 4) for end in ('head', 'tail')]
    names += [f'{part}_{slot}.img' for part in ('boot', 'init_boot', 'dtbo', 'vendor_boot', 'vbmeta')
              for slot in 'ab'] + ['f2fs-superblocks.bin']
    for name in names:
        path = folder / name
        require(path.is_file() and not path.is_symlink() and
                0 < path.stat().st_size == manifest[name]['bytes'], f'{name} size mismatch')
        with path.open('rb') as stream:
            require(hashlib.file_digest(stream, 'sha256').hexdigest() == manifest[name]['sha256'],
                    f'{name} digest mismatch')

    # The community tool expects eight blocks on each side. Never capture
    # adjacent partition contents to fill the unused part of its buffers.
    head = (folder / names[0]).read_bytes()
    tail = (folder / names[1]).read_bytes()
    require(len(head) == 6 * BS and len(tail) == 5 * BS, 'unexpected GPT reservation')
    head, tail = head.ljust(8 * BS, bytes(1)), tail.rjust(8 * BS, bytes(1))
    carve = runpy.run_path(str(CARVE))
    n = carve['header_of'](head[BS:2*BS])['alternate'] + 1
    with redirect_stdout(io.StringIO()):
        ok, ph, bh, old = carve['check']('original', head, tail, n)
    require(ok and ph['first_usable'] == 6 and ph['last_usable'] == n - 6 and
            ph['entries_lba'] == 2 and bh['entries_lba'] == n - 5 and
            ph['count'] == bh['count'] == 32 and ph['entry_size'] == bh['entry_size'] == 128
            and head[BS+56:BS+72] == tail[-BS+56:-BS+72], 'unexpected LUN 0 GPT')
    require(old[14]['name'] == 'userdata' and old[14]['last'] == n - 6 and
            all(not e['type'].int for e in old[15:]), 'expected stock PLQ110 layout')
    sb = (folder / names[-1]).read_bytes()
    require(len(sb) == 2 * BS and sb[1024:BS] == sb[BS+1024:], 'F2FS copies differ')
    magic, = struct.unpack_from('<I', sb, 1024)
    blocks, = struct.unpack_from('<Q', sb, 1024+36)
    segments, = struct.unpack_from('<I', sb, 1024+68)
    main, = struct.unpack_from('<I', sb, 1024+92)
    require(magic == 0xf2f52010 and struct.unpack_from('<III', sb, 1024+16) == (12, 9, 1)
            and blocks == old[14]['last'] - old[14]['first'] + 1, 'unexpected F2FS geometry')
    # OnePlus fs/f2fs/gc.c rounds the shrink delta down to whole sections.
    main_end = main + segments * 512 - CUT
    require(main_end > main and main_end % 512 == 0 and (blocks - main_end) // 512 == CUT // 512,
            'F2FS section count differs from GPT plan')
    with tempfile.TemporaryDirectory(dir=folder) as tmp:
        d = Path(tmp)
        (d / 'gpt-head.bin').write_bytes(head)
        (d / 'gpt-tail.bin').write_bytes(tail)
        (d / 'userdata-meta-before.bin').write_bytes(sb)
        # Suppress the tool's generic on-device instructions. Only inspect its candidate files.
        subprocess.run([sys.executable, '-B', CARVE, d, '--root-gib', '16', '--var-gib', '16'],
                       check=True, stdout=subprocess.DEVNULL)
        a, b = (d / 'gpt-head.new').read_bytes(), (d / 'gpt-tail.new').read_bytes()
    plan = runpy.run_path(str(INSPECT))['inspect'](a, b)
    with redirect_stdout(io.StringIO()):
        ok, _, _, new = carve['check']('candidate', a, b, n)
    require(ok and old[:14] == new[:14] and old[18:] == new[18:] and
            new[14] == {**old[14], 'last': old[14]['last'] - CUT}, 'unexpected partition changes')
    parts = plan['partitions']
    require(parts['darwin']['bytes'] == 16 << 30 and parts['darwin_nvram']['bytes'] == 32 << 20
            and parts['darwin_nvram']['end_lba'] == n - 6
            and parts['darwin']['end_lba'] + 1 == parts['darwin_var']['start_lba']
            and parts['darwin_var']['end_lba'] + 1 == parts['darwin_nvram']['start_lba']
            and 0 <= parts['darwin']['start_lba'] - new[14]['last'] - 1 < 512, 'invalid iOS layout')
    require(a[:BS] + head[BS:3*BS] + a[3*BS:] == head and
            b[:3*BS] + tail[3*BS:4*BS] + b[4*BS:7*BS] + tail[7*BS:] == tail,
            'original four GPT blocks do not restore both copies')
    plan.update(scope='Offline GPT simulation only. No filesystem resize or recovery tested.',
                changed_blocks=[1, 2, n-5, n-1], filesystem_rollback_tested=False,
                original_gpt_sha256=[manifest[name]['sha256'] for name in names[:2]],
                android_retained_blocks=blocks-CUT, section_padding_blocks=blocks-CUT-main_end)
    return plan


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('backup', type=Path)
    print(json.dumps(simulate(parser.parse_args().backup), indent=2))
