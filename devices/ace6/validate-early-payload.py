#!/usr/bin/env python3
"""Validate the exact single-core payload accepted by the Ace 6 early loader."""
import argparse
import json
import struct
import hashlib
from pathlib import Path

MAGIC = 0x50554E58
MAX = 0x04000000 - 0x100000
CMDLINE = b'cpus=1 bootcpu=0\0'

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('payload', type=Path)
    ap.add_argument('--output', type=Path)
    ap.add_argument('--launch-checkpoint', type=int)
    ap.add_argument('--ram-root', action='store_true')
    a = ap.parse_args()
    profile=json.loads((Path(__file__).parent/'ram-root-profile.json').read_text()) if a.ram_root else None
    expected_cmdline=profile['cmdline'].encode()+bytes(1) if profile else CMDLINE
    if a.ram_root and a.launch_checkpoint!=0: raise SystemExit('RAM root requires target 0')
    data = a.payload.read_bytes()
    if len(data) > MAX or len(data) < 8:
        raise SystemExit('payload size outside Ace 6 reservation')
    magic, size = struct.unpack_from('<II', data)
    if magic != MAGIC or size != len(data) - 8:
        raise SystemExit('bad XNUP header')
    at = 8; kernel = cmdline = ramdisk = None; entries = []
    checkpoint = None; terminated = False
    while at + 24 <= len(data):
        name = data[at:at+16].split(b'\0', 1)[0]
        esize, reserved = struct.unpack_from('<II', data, at + 16)
        if not name:
            if any(data[at:at+24]) or at + 24 != len(data): raise SystemExit('bad terminator')
            terminated = True
            break
        end = at + 24 + ((esize + 15) & ~15)
        if reserved or end > len(data): raise SystemExit('bad entry bounds')
        value = data[at+24:at+24+esize]
        entries.append(name.decode('ascii'))
        if name == b'kernel':
            if kernel is not None or len(value) < 32: raise SystemExit('kernel entry invalid')
            magic, cpu, subtype, kind = struct.unpack_from('<IIII', value)
            if (magic, cpu, kind) != (0xFEEDFACF, 0x0100000C, 2):
                raise SystemExit('kernel is not ARM64 MH_EXECUTE')
            kernel = value
        elif name == b'ramdisk':
            if ramdisk is not None or not 32 <= len(value) <= (profile['root_bytes'] if profile else 0x100000):
                raise SystemExit('RAM disk size/duplicate rejected')
            if profile:
                if len(value)!=profile['root_bytes'] or hashlib.sha256(value).hexdigest()!=profile['root_sha256']:
                    raise SystemExit('APFS root differs from exact host-validated candidate')
            else:
                magic, cpu, subtype, kind = struct.unpack_from('<IIII', value)
                if (magic, cpu, kind) != (0xFEEDFACF, 0x0100000C, 2):
                    raise SystemExit('RAM disk must be a small ARM64 static hello executable')
            ramdisk = value
        elif name == b'cmdline':
            if cmdline is not None or value != expected_cmdline: raise SystemExit('cmdline contract mismatch')
            cmdline = value
        elif name == b'checkpoint':
            if checkpoint is not None or value != b'1\0':
                raise SystemExit('checkpoint contract mismatch')
            checkpoint = value
        else:
            raise SystemExit('entry not permitted: ' + name.decode('ascii', 'replace'))
        at = end
    if not terminated or kernel is None or cmdline is None or checkpoint is None:
        raise SystemExit('kernel, cmdline, checkpoint and terminator are required')
    if a.launch_checkpoint == 0 and ramdisk is None:
        raise SystemExit('Non-checkpoint kernel entry requires the bounded hello RAM disk')
    report = {'payload': str(a.payload), 'bytes': len(data), 'entries': entries,
              'kernel_bytes': len(kernel), 'cmdline': expected_cmdline[:-1].decode(), 'checkpoint': 1,
              'payload_base': '0xc0000000', 'reservation_bytes': '0x4000000',
              'contract_valid': True, 'hardware_tested': False,
              'xnu_executed': False}
    report['ramdisk_bytes'] = len(ramdisk) if ramdisk else 0
    report['launch_checkpoint'] = a.launch_checkpoint
    report['ram_root_profile'] = bool(profile)
    if a.output: a.output.write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))

if __name__ == '__main__': main()
