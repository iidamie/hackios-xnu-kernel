#!/usr/bin/env python3
"""Build the isolated early loader; this does not package or boot a phone image."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent

def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--llvm-bin', type=Path, required=True)
    ap.add_argument('--output-dir', type=Path, required=True)
    ap.add_argument('--high-ram', action='store_true', help='Isolated ABI-v2 profile; requires a DXE-owned 1GiB high window')
    ap.add_argument('--expanded-ram', action='store_true', help='Isolated ABI-v3 6 GiB candidate; requires --high-ram')
    ap.add_argument('--ram-root', action='store_true', help='Isolated ABI-v4 exact APFS root with persistent init and verbose console')
    args = ap.parse_args()
    if args.ram_root and not args.expanded_ram: ap.error('--ram-root requires --expanded-ram')
    if args.expanded_ram and not args.high_ram: ap.error('--expanded-ram requires --high-ram')
    out = args.output_dir.resolve()
    out.mkdir(parents=True, exist_ok=False)
    src = HERE.parents[1] / 'xnuloader'
    suffix = '.exe' if sys.platform == 'win32' else ''
    clang = args.llvm_bin.resolve() / ('clang' + suffix)
    linker = args.llvm_bin.resolve() / ('lld-link' + suffix)
    link_args = []
    if not linker.exists():
        linker = args.llvm_bin.resolve() / ('ld.lld' + suffix)
        link_args = ['-flavor', 'link']
    identity = subprocess.check_output([sys.executable, str(src / 'mkidentity.py'), '--placeholder'])
    (out / 'identity.h').write_bytes(identity)
    obj, image = out / 'ace6-early-loader.obj', out / 'ace6-early-loader.efi'
    command = [str(clang), '--target=aarch64-unknown-windows', '-DHAKIOS_ACE6_EARLY=1',
               '-ffreestanding', '-fno-builtin', '-fno-stack-protector', '-fshort-wchar',
               '-mgeneral-regs-only', '-O1', '-Wall', '-Wextra', '-Werror',
               '-Wno-unused-parameter', '-Wno-unused-function', '-Wno-unused-const-variable',
               '-I', str(out), '-c', str(src / 'loader.c'), '-o', str(obj)]
    if args.high_ram: command.insert(3, '-DHAKIOS_ACE6_HIGH_RAM=1')
    if args.expanded_ram: command.insert(3, '-DHAKIOS_ACE6_EXPANDED_RAM=1')
    if args.ram_root: command.insert(3, '-DHAKIOS_ACE6_RAM_ROOT=1')
    subprocess.run(command, check=True)
    subprocess.run([str(linker), *link_args, '/subsystem:efi_application', '/entry:efi_main',
                    '/nodefaultlib', '/base:0', '/dynamicbase', '/out:' + str(image), str(obj)], check=True)
    data = image.read_bytes()
    pe = struct.unpack_from('<I', data, 60)[0]
    assert data[pe:pe+4] == b'PE\0\0'
    machine = struct.unpack_from('<H', data, pe + 4)[0]
    subsystem = struct.unpack_from('<H', data, pe + 24 + 68)[0]
    assert machine == 0xaa64 and subsystem == 10, (machine, subsystem)
    if args.high_ram:
        stamp=struct.pack('<5Q',0x314E495736454341,0x900000000,0xA80000000 if args.expanded_ram else 0x940000000,0x3448434E554C3641 if args.ram_root else 0x3348434E554C3641 if args.expanded_ram else 0x3248434E554C3641,4 if args.ram_root else 3 if args.expanded_ram else 2)
        if data.count(stamp)!=1: raise ValueError('Compiled high-window stamp missing or duplicated')
    report = dict(profile='ace6-high-ram' if args.high_ram else 'ace6-early', image_sha256=hashlib.sha256(data).hexdigest(),
                  image_bytes=len(data), machine=hex(machine), subsystem=subsystem,
                  command=command, placeholder_identity=True, hardware_tested=False,
                  launch_contract='early-loader-contract.h v%d, 64-byte UEFI LoadOptions' % (4 if args.ram_root else 3 if args.expanded_ram else 2 if args.high_ram else 1),
                  ram_root=args.ram_root,
                  expanded_ram=args.expanded_ram,
                  high_ram=args.high_ram,
                  allowed_checkpoints=[0, 999, 1, 2, 3, 4, 5, 11, 21, 50, 51, 54, 56, 60, 70, 71, 72, 73, 74, 75],
                  note='EFI application only; not an Android boot image. Requires a qualified DXE launcher.')
    report['source_sha256'] = {str(p.relative_to(HERE.parents[1])):hashlib.sha256(p.read_bytes()).hexdigest()
        for p in (src/'loader.c', src/'efi.h', src/'return-path.h', HERE/'early-loader-entry.h', HERE/'early-loader-contract.h', HERE/'ram-root-profile.h')}
    (out / 'build-provenance.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report, indent=2))

if __name__ == '__main__':
    main()
