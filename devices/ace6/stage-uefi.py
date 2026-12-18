#!/usr/bin/env python3
"""Stage the diagnostic-only UEFI package from this unit's measured layout.

Does not produce an Android boot image, flash a phone, or stage vendor binaries.
The Mu source must be the inspected revision. Its library defaults are reused
without its normal component list, so BDS/storage/USB/variable drivers stay out
of the diagnostic firmware volume.
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import shutil
import subprocess

HERE=Path(__file__).resolve().parent
MU_REV='8471e47f5248ebbffc2e6196b683204163efe155'


def memory_regions(layout, nodes):
    regions=[]
    for node in layout['memory_nodes']:
        props=node['properties']
        label=props.get('mem-label',{}).get('ascii')
        if not label or label=='NOMAP': continue
        if not re.fullmatch(r'[A-Za-z0-9_]+',label) or len(label)>=32: raise ValueError('Invalid memory label')
        raw=bytes.fromhex(props['reg']['hex'])
        if len(raw)!=16: raise ValueError('Unexpected native memory tuple')
        address,size=int.from_bytes(raw[:8],'big'),int.from_bytes(raw[8:],'big')
        field=lambda name:int(props[name]['hex'],16)
        hob={0:'AddMem',4:'NoHob',5:'AddDev'}[field('build-hob')]
        cache={0x02:'WRITE_BACK',0x22:'WRITE_BACK_XN',0x20:'WRITE_THROUGH_XN',
               0x25:'UNCACHED_UNBUFFERED_XN',0x09:'NS_DEVICE'}[field('cache-attributes')]
        if address%4096 or not size or size%4096: raise ValueError('Unaligned memory region: '+label)
        regions.append(dict(name=label,address=address,bytes=size,hob=hob,
                            resource_type=field('resource-type'),attributes=field('resource-attribute'),
                            memory_type=field('memory-type'),cache=cache))
    # Native pre-OS configuration has a larger heap. Keep only the contiguous
    # range also present in this Android runtime's RAM map, stopping before its
    # reserved hwfence region. Do not promote other reservations to free memory.
    data=nodes['/memory']['reg']
    banks=[(int.from_bytes(data[i:i+8],'big'),int.from_bytes(data[i+8:i+16],'big')) for i in range(0,len(data),16)]
    heap=next(r for r in regions if r['name']=='DXE_Heap')
    bank=next((a,s) for a,s in banks if a<=heap['address']<a+s)
    heap['native_bytes']=heap['bytes']
    heap['bytes']=min(heap['bytes'],bank[0]+bank[1]-heap['address'])
    if heap['bytes']<0x08000000: raise ValueError('Insufficient qualified DXE heap')
    for i,a in enumerate(regions):
        for b in regions[i+1:]:
            if a['address']<b['address']+b['bytes'] and b['address']<a['address']+a['bytes']:
                raise ValueError('Overlapping UEFI descriptors: '+a['name']+' / '+b['name'])
    for p,props in nodes.items():
        if not p.startswith('/reserved-memory/'): continue
        raw=props.get('reg',b'')
        if not raw: continue
        if len(raw)%16: raise ValueError('Unexpected runtime reservation tuple: '+p)
        for at in range(0,len(raw),16):
            start,size=int.from_bytes(raw[at:at+8],'big'),int.from_bytes(raw[at+8:at+16],'big')
            if heap['address']<start+size and start<heap['address']+heap['bytes']:
                raise ValueError('DXE heap overlaps runtime reservation: '+p)
    if len(regions)>128: raise ValueError('Too many memory descriptors')
    return regions


def add_ram_map_probe(regions, nodes, iomem, size=0x40000000, *, base=0x900000000):
    """Map one audited high range without exposing it to either HOB allocator."""
    if (base, size) not in ((0x900000000, 0x40000000), (0x900000000, 0x180000000),
                            (0x8C0000000, 0x230000000)):
        raise ValueError('Unsupported RAM window size or base')
    end = base + size
    def covered(parts):
        cursor = base
        for lo, length in sorted(parts):
            if lo + length <= cursor: continue
            if lo > cursor: return False
            cursor = max(cursor, lo + length)
            if cursor >= end: return True
        return False
    def overlap(lo, length): return length > 0 and base < lo + length and lo < end
    # Use the common tuple parser, including every reservation tuple.
    spec = importlib.util.spec_from_file_location('probe_preflight', HERE/'preflight.py')
    preflight = importlib.util.module_from_spec(spec); spec.loader.exec_module(preflight)
    banks = [r for p in nodes if nodes[p].get('device_type') == b'memory\0'
             for r in preflight.tuples(nodes, p)]
    if not covered(banks):
        raise ValueError('High RAM probe outside FDT memory')
    for p in nodes:
        if p.startswith('/reserved-memory/'):
            if any(overlap(a, s) for a, s in preflight.tuples(nodes, p)):
                raise ValueError('High RAM probe overlaps FDT reservation: '+p)
    if any(overlap(r['address'], r['bytes']) for r in regions):
        raise ValueError('High RAM probe overlaps native UEFI map')
    resources = []
    for line in iomem.splitlines():
        match = re.fullmatch(r'\s*([0-9a-f]+)-([0-9a-f]+) : (.+)', line)
        if not match: raise ValueError('Malformed Android iomem')
        first, last, label = match.groups()
        a, b = int(first, 16), int(last, 16)+1
        if b <= a: raise ValueError('Invalid iomem bounds')
        resources.append((a, b-a, label))
    if not covered([(a,s) for a,s,label in resources if label == 'System RAM']):
        raise ValueError('High RAM probe outside Android System RAM')
    if any(label != 'System RAM' and overlap(a, s) for a, s, label in resources):
        raise ValueError('High RAM probe overlaps Android resource')
    # NoHob alone does not suppress allocation HOBs for SYS_MEM. Use a
    # non-SYS_MEM resource type AND reserved memory type, so AddHob emits
    # neither resource nor allocation HOB. Only the CPU translation is added.
    probe = dict(name='HighRam_MapOnly', address=base, bytes=size, hob='NoHob',
                 resource_type=5, attributes=0, memory_type=0, cache='WRITE_BACK_XN')
    return regions + [probe]


def validate_timer_ramdisk(payload):
    """Only the previously tested 16,496-byte raw-syscall program is allowed."""
    at=8;programs=[]
    while at+24<=len(payload) and payload[at]:
        size=int.from_bytes(payload[at+16:at+20],'little')
        end=at+24+((size+15)&~15)
        if end>len(payload): raise ValueError('Truncated timer payload')
        if payload[at:at+16].rstrip(b'\0')==b'ramdisk':
            programs.append(payload[at+24:at+24+size])
        at=end
    expected='de4ad2d0852452ed570aaef96753718c6eae9c8710e118d3a2a7db1db27816f8'
    if len(programs)!=1 or len(programs[0])!=16496 or hashlib.sha256(programs[0]).hexdigest()!=expected:
        raise ValueError('High timer probe requires exact previously tested static PID1 program')
    return dict(program_bytes=16496,program_sha256=expected)


def validate_framebuffer_kernel(payload, inspection):
    at=8;entries={}
    while at+24<=len(payload) and payload[at]:
        size=int.from_bytes(payload[at+16:at+20],'little');end=at+24+((size+15)&~15)
        if end>len(payload):raise ValueError('Truncated framebuffer payload')
        name=payload[at:at+16].rstrip(b'\0')
        if name in entries:raise ValueError('Duplicate framebuffer payload entry')
        entries[name]=payload[at+24:at+24+size];at=end
    kernel=entries.get(b'kernel',b'')
    markers=(b'=== ACE6 XNU FRAMEBUFFER PROBE V1 ===',
             b'ACE6 XNU FB MEMORY PASS; mapping, readback and restore verified.')
    if (b'ramdisk' in entries or not all(x in kernel for x in markers) or
        hashlib.sha256(kernel).hexdigest()!=inspection['kernel_sha256'] or
        not inspection['fits_early_test_window'] or inspection['window_start']!='0x900000000' or
        inspection['window_bytes']!=0x40000000):
        raise ValueError('Framebuffer probe requires exact inspected kernel-only payload')
    return inspection['kernel_sha256']


def add_touch_state_region(regions,nodes,facts):
    spec=importlib.util.spec_from_file_location('touch_preflight',HERE/'preflight.py')
    preflight=importlib.util.module_from_spec(spec);spec.loader.exec_module(preflight)
    expected={'serial_engine_base':'0xa90000','gcc_base':'0x100000','gcc_bytes':'0x1f4200',
        'tlmm_base':'0xf000000','tlmm_gpio_register_offset':'0x100000',
        'clock_vote_offset':'0x52008','clock_vote_mask':'0x4300000',
        'se_clock_cbcr_offset':'0x183cc','m_ahb_cbcr_offset':'0x23140','s_ahb_cbcr_offset':'0x23144',
        'spi_pins':[48,49,50,51],'reset_gpio':161,'irq_gpio':162}
    if any(facts.get(k)!=v for k,v in expected.items()):raise ValueError('Touch facts differ from compiled probe geometry')
    active=lambda n:nodes[n].get('status',b'okay\0') in (b'okay\0',b'ok\0')
    if not all(active(facts[k]) for k in ('device_node','bus_node','controller_node')):
        raise ValueError('Touch probe requires active HBP path')
    if nodes[facts['bus_node']].get('compatible')!=b'oplus,hbp_spi_bus\0':
        raise ValueError('Touch probe requires measured HBP bus')
    if preflight.tuples(nodes,facts['controller_node'])!=[(0xa90000,0x4000)]:
        raise ValueError('Touch serial engine changed')
    gcc=next(p for p in nodes if p.endswith('/clock-controller@100000'))
    if preflight.tuples(nodes,gcc)!=[(0x100000,0x1f4200)]:raise ValueError('GCC geometry changed')
    region=dict(name='Touch_GCC_ReadOnly',address=0x100000,bytes=0x1f5000,hob='AddDev',
        resource_type=1,attributes=0x400,memory_type=11,cache='NS_DEVICE')
    for r in regions:
        if preflight.overlaps(region['address'],region['bytes'],r['address'],r['bytes']):
            raise ValueError('Touch GCC mapping overlaps native descriptor')
    for p in nodes:
        if p.startswith('/reserved-memory/') and any(preflight.overlaps(0x100000,0x1f5000,a,s)
                                                    for a,s in preflight.tuples(nodes,p)):
            raise ValueError('Touch GCC mapping overlaps reservation')
    return regions+[region]


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--mu',type=Path,required=True)
    ap.add_argument('--layout',type=Path,required=True)
    ap.add_argument('--fdt',type=Path,required=True)
    ap.add_argument('--early-loader',type=Path)
    ap.add_argument('--early-payload',type=Path)
    ap.add_argument('--high-ram-launch',action='store_true',help='Separate ABI-v2 launcher with a preclaimed high kernel window')
    ap.add_argument('--high-ram-timer-probe',action='store_true',help='Explicit bounded high-window PID1 timer probe; exact known program only')
    ap.add_argument('--framebuffer-probe',action='store_true',help='Explicit bounded checkpoint75 display probe')
    ap.add_argument('--touch-state-probe',action='store_true',help='Read GPIO/clock state only; no kernel or SPI transactions')
    ap.add_argument('--touch-facts',type=Path,default=HERE/'touch-hardware.json')
    ap.add_argument('--probe-kernel-report',type=Path,help='Actual linked probe kernel bounds/hash report')
    ap.add_argument('--ram-map-probe',action='store_true',help='Map-only high RAM diagnostic; no XNU or candidate RAM accesses')
    ap.add_argument('--ram-alloc-probe',action='store_true',help='High RAM allocator/coexistence diagnostic; no XNU')
    ap.add_argument('--ram-pattern-probe',action='store_true',help='High RAM page-sampled read/write diagnostic; no XNU')
    ap.add_argument('--iomem',type=Path,help='Private Android /proc/iomem snapshot required for map probe')
    ap.add_argument('--checkpoint',type=int,choices=(0,999,1,2,3,4,5,11,21,50,51,54,56,60,70,71,72,73,74,75),default=999)
    ap.add_argument('--expanded-ram-launch',action='store_true',help='ABI-v3 6 GiB candidate with combined RAM samples and known PID1 timer')
    ap.add_argument('--ram-root-boot',action='store_true',help='Isolated ABI-v4 exact APFS root and persistent init; native text console')
    args=ap.parse_args()
    if args.ram_root_boot and (not (args.high_ram_launch and args.expanded_ram_launch and args.checkpoint==0) or args.high_ram_timer_probe or args.framebuffer_probe):
        raise SystemExit('RAM root requires expanded high target 0 and excludes timer/framebuffer probes')
    if args.expanded_ram_launch and not (args.high_ram_launch and (args.high_ram_timer_probe or args.ram_root_boot) and args.checkpoint == 0):
        raise SystemExit('Expanded RAM requires explicit high launcher and bounded timer target 0')
    high_bytes = 0x180000000 if args.expanded_ram_launch else 0x40000000
    if bool(args.early_loader)!=bool(args.early_payload):
        raise SystemExit('Early loader and payload must be provided together')
    if sum((args.ram_map_probe,args.ram_alloc_probe,args.ram_pattern_probe))>1:
        raise SystemExit('Choose one RAM diagnostic mode')
    args.ram_alloc_probe=args.ram_alloc_probe or args.ram_pattern_probe
    ram_probe=args.ram_map_probe or args.ram_alloc_probe
    if args.touch_state_probe and (ram_probe or args.early_loader or args.high_ram_launch or args.framebuffer_probe or args.high_ram_timer_probe):
        raise SystemExit('Touch-state probe prohibits XNU assets and other probes')
    if ram_probe and (args.early_loader or not args.iomem):
        raise SystemExit('Map probe requires --iomem and prohibits XNU assets')
    if args.high_ram_timer_probe and (not args.high_ram_launch or args.checkpoint!=0):
        raise SystemExit('High timer probe requires --high-ram-launch and checkpoint 0')
    if args.framebuffer_probe and (not args.high_ram_launch or args.checkpoint!=75 or not args.probe_kernel_report):
        raise SystemExit('Framebuffer probe requires high launcher, checkpoint75 and inspected kernel report')
    if args.checkpoint==75 and not args.framebuffer_probe:
        raise SystemExit('Checkpoint75 requires explicit --framebuffer-probe')
    if args.high_ram_launch and (ram_probe or not args.early_loader or not args.iomem or
                                 (args.checkpoint not in (999,1,5,11,21,74) and not args.high_ram_timer_probe and not args.framebuffer_probe and not args.ram_root_boot)):
        raise SystemExit('High launcher requires loader/payload, iomem and bounded checkpoint 999/1/5/11/21/74')
    map_high=ram_probe or args.high_ram_launch
    mu=args.mu.resolve()
    revision=subprocess.check_output(['git','-C',str(mu),'rev-parse','HEAD'],text=True).strip()
    if revision!=MU_REV: raise SystemExit('Unexpected Mu revision: '+revision)
    spec=importlib.util.spec_from_file_location('soc_args',HERE.parents[1]/'tools/soc-args.py')
    soc=importlib.util.module_from_spec(spec);spec.loader.exec_module(soc)
    fdt=args.fdt.read_bytes(); nodes=soc.nodes_of(fdt)
    if b'qcom,sun\0' not in nodes['']['compatible']: raise SystemExit('Not the measured SM8750 platform')
    layout=json.loads(args.layout.read_text())
    regions=memory_regions(layout,nodes)
    if args.touch_state_probe:
        regions=add_touch_state_region(regions,nodes,json.loads(args.touch_facts.read_text()))
    if map_high:
        regions=add_ram_map_probe(regions,nodes,args.iomem.read_text(),high_bytes)
        # The FDT reserve table is independent of /reserved-memory nodes.
        offset=int.from_bytes(fdt[16:20],'big')
        while True:
            if offset+16>len(fdt): raise ValueError('Truncated FDT reserve table')
            a=int.from_bytes(fdt[offset:offset+8],'big'); s=int.from_bytes(fdt[offset+8:offset+16],'big')
            offset+=16
            if not (a or s): break
            if s and a<0x900000000+high_bytes and 0x900000000<a+s:
                raise ValueError('High RAM probe overlaps FDT reserve table')
    by_name={r['name']:r for r in regions}
    if (by_name['UEFI_FD']['address'],by_name['UEFI_FD']['bytes'])!=(0xa7000000,0x400000):
        raise SystemExit('Original FD geometry changed; re-audit the platform')
    if by_name['Display_Reserved']['address']!=0xfc800000: raise SystemExit('Framebuffer changed')
    target=mu/'Platforms/OnePlus/ace6Pkg'
    shutil.copytree(HERE/'uefi/files/ace6Pkg',target,dirs_exist_ok=True)
    # Exercise the actual loader's context switch, not a diagnostic imitation.
    shutil.copyfile(HERE.parents[1]/'xnuloader/return-path.h',
                    target/'Diagnostic/return-path.h')
    shutil.copyfile(HERE/'early-loader-contract.h',target/'Diagnostic/early-loader-contract.h')
    shutil.copyfile(HERE/'ram-root-profile.h',target/'Diagnostic/ram-root-profile.h')
    (target/'Diagnostic/LaunchConfig.h').write_text(
        '#define ACE6_LAUNCH_ENABLED %d\n#define ACE6_LAUNCH_CHECKPOINT %d\n#define ACE6_LAUNCH_HIGH_RAM %d\n' %
        (bool(args.early_loader),args.checkpoint,args.high_ram_launch))
    (target/'Diagnostic/RamMapProbe.h').write_text(
        '#define ACE6_RAM_MAP_PROBE %d\n#define ACE6_RAM_ALLOC_PROBE %d\n#define ACE6_RAM_PATTERN_PROBE %d\n'
        '#define ACE6_RAM_PROBE_BASE 0x900000000ULL\n'
        '#define ACE6_RAM_PROBE_BYTES 0x40000000ULL\n' % (ram_probe,args.ram_alloc_probe,args.ram_pattern_probe))
    (target/'Diagnostic/TouchStateProbe.h').write_text('#define ACE6_TOUCH_STATE_PROBE %d\n' % args.touch_state_probe)
    with (target/'Diagnostic/LaunchConfig.h').open('a') as config:
        config.write('#define ACE6_LAUNCH_EXPANDED_RAM %d\n' % args.expanded_ram_launch)
        config.write('#define ACE6_LAUNCH_RAM_ROOT %d\n' % args.ram_root_boot)
    if args.early_loader:
        # Only explicit source paths; generated binaries stay in private build trees.
        loader=args.early_loader.read_bytes(); payload=args.early_payload.read_bytes()
        if len(loader)<128 or loader[:2]!=b'MZ':raise SystemExit('Early loader is not a PE image')
        high_stamp=bytes.fromhex('4143453657494e31')
        if args.high_ram_launch:
            import struct
            expected=struct.pack('<5Q',0x314E495736454341,0x900000000,0x900000000+high_bytes,0x3448434E554C3641 if args.ram_root_boot else 0x3348434E554C3641 if args.expanded_ram_launch else 0x3248434E554C3641,4 if args.ram_root_boot else 3 if args.expanded_ram_launch else 2)
            if loader.count(expected)!=1: raise ValueError('Loader lacks exact high-window ABI-v2 stamp')
        elif high_stamp in loader:
            raise ValueError('High loader requires explicit --high-ram-launch')
        check=HERE/'validate-early-payload.py'
        subprocess.run(['python3',str(check),str(args.early_payload),
                        '--launch-checkpoint',str(args.checkpoint)]+(['--ram-root'] if args.ram_root_boot else []),check=True)
        if args.high_ram_timer_probe: validate_timer_ramdisk(payload)
        if args.framebuffer_probe:
            validate_framebuffer_kernel(payload,json.loads(args.probe_kernel_report.read_text()))
            if b'ACE6 XNU FRAMEBUFFER MEMORY PASS; visual confirmation required.' not in loader:
                raise ValueError('Loader lacks framebuffer-specific result gate')
        assets=target/'Assets';assets.mkdir(exist_ok=True)
        (assets/'loader.efi').write_bytes(loader);(assets/'payload.xnup').write_bytes(payload)
        fdf=target/'ace6.fdf';text=fdf.read_text()
        marker='[FV.FVMAIN_COMPACT]'
        files='''FILE FREEFORM = 6761479B-9B11-4A3C-BC80-AFC55FC2E632 {
  SECTION RAW = ace6Pkg/Assets/loader.efi
}
FILE FREEFORM = D7E389F2-245D-4E69-991F-C5A1F7C205D6 {
  SECTION RAW = ace6Pkg/Assets/payload.xnup
}

'''
        text=text.replace(marker,files+marker)
        fdf.write_text(text)
    common=(mu/'Silicon/Silicium/SiliciumPkg/SiliciumPkg.dsc.inc').read_text()
    marker=re.search(r'^\[Components\]',common,re.M)
    if not marker: raise SystemExit('Upstream component boundary missing')
    inc=target/'Include/Silicium-stage1.dsc.inc';inc.parent.mkdir(parents=True,exist_ok=True)
    defaults=common[:marker.start()]
    # The common graphics DynamicEx PCD belongs to MsGraphicsPkg, which is not
    # part of this framebuffer-only image. Keep all other upstream defaults.
    defaults=re.sub(r'(?ms)^\[PcdsDynamicExDefault\].*?(?=^\[|\Z)','',defaults)
    inc.write_text('# Generated library defaults from pinned Mu-Silicium; original notices retained.\n'+defaults)
    lines=['// SPDX-License-Identifier: MIT',
           '// Generated hardware facts: original XBL configuration; DXE heap clipped to runtime RAM.',
           '#include <Library/MemoryMapLib.h>',
           'STATIC EFI_MEMORY_REGION_DESCRIPTOR Regions[] = {']
    for r in regions:
        lines.append('  {"%s", 0x%XULL, 0x%XULL, %s, 0x%X, 0x%XULL, 0x%X, %s},' %
                     (r['name'],r['address'],r['bytes'],r['hob'],r['resource_type'],r['attributes'],r['memory_type'],r['cache']))
    lines+=['};','VOID GetMemoryMap (EFI_MEMORY_REGION_DESCRIPTOR **Map, UINT8 *Count) {',
            '  *Map = Regions; *Count = ARRAY_SIZE (Regions);','}']
    (target/'Library/MemoryMapLib/MemoryMapLib.c').write_text('\n'.join(lines)+'\n')
    report=dict(mu_revision=revision,source_fdt_sha256=hashlib.sha256(fdt).hexdigest(),
                native_config_offset=layout['offset'],regions=regions,
                fd_base=by_name['UEFI_FD']['address'],fd_bytes=by_name['UEFI_FD']['bytes'],
                included_modules=['SEC','DXE core','PCD','Arm CPU','SimpleFb','Ace6Diagnostic'],
                no_vendor_binaries=True,no_storage_usb_bds_variable_drivers=True,hardware_tested=False,
                ram_map_probe=ram_probe,ram_alloc_probe=args.ram_alloc_probe,ram_pattern_probe=args.ram_pattern_probe,
                high_ram_launch=args.high_ram_launch,
                expanded_ram_launch=args.expanded_ram_launch,
                ram_root_boot=args.ram_root_boot,
                high_window_bytes=high_bytes if args.high_ram_launch else None,
                bounded_userspace_timer=args.high_ram_timer_probe,
                framebuffer_probe=args.framebuffer_probe,
                touch_state_probe=args.touch_state_probe,
                source_iomem_sha256=hashlib.sha256(args.iomem.read_bytes()).hexdigest() if map_high else None)
    (target/'stage1-layout.json').write_text(json.dumps(report,indent=2)+'\n')
    print('Staged',target,'with',len(regions),'non-overlapping memory regions')
    print('FD: 0xA7000000 + 0x400000; heap:',hex(by_name['DXE_Heap']['bytes']))


if __name__=='__main__':main()
