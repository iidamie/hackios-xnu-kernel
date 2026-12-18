#!/usr/bin/env python3
"""Inspect this unit's FDT and original UEFI ELF; never open a device or flash it.

Inventory mode returns zero after collecting valid input. --require-bootable
returns 2 while any handoff gate remains unresolved; inventory is not a boot test.
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import struct
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
WORKSPACE = ROOT.parent


def overlaps(a, size_a, b, size_b):
    return size_a > 0 and size_b > 0 and a < b + size_b and b < a + size_a


def tuples(nodes, node):
    props = nodes[node]
    if 'reg' not in props or not node:
        return []
    parent = nodes[node.rsplit('/', 1)[0]]
    ac = int.from_bytes(parent.get('#address-cells', b'\0\0\0\2'), 'big')
    sc = int.from_bytes(parent.get('#size-cells', b'\0\0\0\1'), 'big')
    if ac not in (1, 2) or sc not in (0, 1, 2):
        raise ValueError(f'Unsupported reg layout at {node}')
    data, stride = props['reg'], (ac + sc) * 4
    if len(data) % stride:
        raise ValueError(f'Incomplete reg tuple at {node}')
    return [(int.from_bytes(data[i:i+ac*4], 'big'),
             int.from_bytes(data[i+ac*4:i+stride], 'big') if sc else 0)
            for i in range(0, len(data), stride)]


def elf_segments(blob):
    if blob[:6] != b'\x7fELF\x02\x01' or len(blob) < 64:
        raise ValueError('Expected a little-endian ELF64 UEFI image')
    offset = struct.unpack_from('<Q', blob, 32)[0]
    stride, count = struct.unpack_from('<HH', blob, 54)
    if stride < 56 or offset + stride * count > len(blob):
        raise ValueError('Invalid ELF program-header bounds')
    out = []
    for i in range(count):
        kind, flags, at, va, pa, size, memory, alignment = struct.unpack_from('<IIQQQQQQ', blob, offset+i*stride)
        if kind != 1 or not memory:
            continue
        if size > memory or at + size > len(blob):
            raise ValueError('Invalid ELF load-segment bounds')
        out.append(dict(address=pa or va, file_offset=at, file_bytes=size,
                        memory_bytes=memory, flags=flags, alignment=alignment))
    return out


def inspect(fdt, uefi_image):
    blob = fdt.read_bytes()
    if len(blob) < 40 or blob[:4] != b'\xd0\x0d\xfe\xed' or struct.unpack_from('>I', blob, 4)[0] != len(blob):
        raise ValueError('Invalid or truncated runtime FDT')
    spec = importlib.util.spec_from_file_location('soc_args', ROOT/'tools/soc-args.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    nodes = module.nodes_of(blob)
    compat = lambda p: nodes[p].get('compatible', b'').rstrip(b'\0').decode().split('\0')
    if 'qcom,sun' not in compat('') or nodes[''].get('qcom,board-id') != struct.pack('>II', 0x50008, 0):
        raise ValueError('FDT does not match the measured Ace 6 board')
    cpus = [dict(path=p, mpidr=tuples(nodes, p)[0][0]) for p in nodes
            if re.fullmatch(r'/cpus/cpu@[0-9a-f]+', p)]
    reservations = [dict(path=p, address=a, bytes=s) for p in nodes if p.startswith('/reserved-memory/')
                    for a, s in tuples(nodes, p) if s]
    reserve_at = struct.unpack_from('>I', blob, 16)[0]
    while True:
        if reserve_at + 16 > len(blob):
            raise ValueError('Unterminated FDT reservation table')
        a, s = struct.unpack_from('>QQ', blob, reserve_at)
        reserve_at += 16
        if not (a or s): break
        reservations.append(dict(path='FDT reservation table', address=a, bytes=s))
    loader = (ROOT/'xnuloader/loader.c').read_text(encoding='utf8')
    payload = int(re.search(r'#define PAYLOAD_BASE\s+(0x[0-9a-fA-F]+)', loader)[1], 16)
    payload_size = int(re.search(r'#define PAYLOAD_MAX_SIZE\s+(0x[0-9a-fA-F]+)', loader)[1], 16)
    conflicts = [r for r in reservations if overlaps(payload, payload_size, r['address'], r['bytes'])]
    segments = elf_segments(uefi_image.read_bytes())
    gic = next(p for p in nodes if 'arm,gic-v3' in compat(p))
    psci = next(p for p in nodes if 'arm,psci-1.0' in compat(p))
    timer = next(p for p in nodes if 'arm,armv8-timer' in compat(p))
    gates = [
        'Full OS boot remains unqualified; early checkpoint success does not qualify memory management, drivers or user space.',
        'Use the explicit HAKIOS_ACE6_EARLY profile; normal loader auto-detection and QEMU fallback are unsuitable.',
        'CPU MPIDRs are non-linear across Aff1/Aff2; the reference core_shift formula must not be used for 8-core startup.',
        'This static hardware inventory does not authenticate separate private checkpoint evidence; see device README and versioned test records.',
        'Selected payload and kernel windows must be simultaneously claimed on the running firmware before kernel use.',
    ]
    if conflicts: gates.insert(0, 'Reference loader payload region intersects runtime FDT reservations.')
    return dict(board='ace6',soc='sm8750',fdt_bytes=len(blob),node_count=len(nodes),
                fdt_sha256=hashlib.sha256(blob).hexdigest(),cpu_mpidrs=cpus,
                gic=dict(path=gic,regions=tuples(nodes,gic)),
                psci_method=nodes[psci]['method'].rstrip(b'\0').decode(),
                timer_frequency=int.from_bytes(nodes[timer]['clock-frequency'],'big'),
                memory=tuples(nodes,'/memory'),reserved_memory=reservations,
                original_uefi_load_segments=segments,
                reference_payload=dict(address=payload,bytes=payload_size,conflicts=conflicts),
                bootable=False,blocking_reasons=gates)


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--fdt',type=Path,default=WORKSPACE/'device-info/device-tree.dtb')
    ap.add_argument('--uefi-image',type=Path,default=WORKSPACE/'images/uefi.img')
    ap.add_argument('--report',type=Path,default=HERE/'build/preflight.json')
    ap.add_argument('--require-bootable',action='store_true')
    args=ap.parse_args()
    try: result=inspect(args.fdt,args.uefi_image)
    except (ValueError,KeyError,StopIteration,OSError,struct.error) as exc:
        print(f'ace6-preflight: invalid input: {exc}',file=sys.stderr);return 1
    args.report.parent.mkdir(parents=True,exist_ok=True)
    args.report.write_text(json.dumps(result,indent=2)+'\n',encoding='utf8')
    print(f"ace6-preflight: {len(result['cpu_mpidrs'])} CPU nodes, {result['node_count']} FDT nodes; {args.report}")
    print('ace6-preflight: NOT BOOTABLE; unresolved handoff gates:')
    for gate in result['blocking_reasons']: print('  - '+gate)
    return 2 if args.require_bootable else 0


if __name__=='__main__': sys.exit(main())
