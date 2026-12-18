"""Check an early XNU Mach-O against the allocation-tested memory window."""
import argparse
import hashlib
import json
from pathlib import Path
import struct

KERNEL_BASE=0xfffffff004000000
LINK_OFFSET=0x03000000
PAGE=0x4000
def align(value):return (value+PAGE-1)//PAGE*PAGE

def inspect(blob,layout,*,allow_unqualified=False):
    if len(blob)<32:raise ValueError('Truncated Mach-O')
    magic,cpu,subtype,kind,count,command_bytes,flags,reserved=struct.unpack_from('<8I',blob)
    if (magic,cpu,kind)!=(0xfeedfacf,0x100000c,2):raise ValueError('Expected ARM64 executable Mach-O')
    if count>4096 or 32+command_bytes>len(blob):raise ValueError('Invalid Mach-O command bounds')
    offset=32;segments=[];entry=None
    for index in range(count):
        if offset+8>32+command_bytes:raise ValueError('Truncated load command')
        command,size=struct.unpack_from('<II',blob,offset)
        if size<8 or size%8 or offset+size>32+command_bytes:raise ValueError('Invalid load command size')
        if command==0x19:
            if size<72:raise ValueError('Truncated segment command')
            name,vm,vmsize,fileoff,filesize,maxprot,initprot,nsects,segflags=struct.unpack_from('<16s4Q4I',blob,offset+8)
            if size!=72+nsects*80 or filesize>vmsize or fileoff+filesize>len(blob) or vm+vmsize>1<<64:raise ValueError('Invalid segment bounds')
            if vmsize:
                segments.append({'name':name.rstrip(b'\0').decode('ascii'),'vm':vm,'bytes':vmsize,
                                 'file_offset':fileoff,'file_bytes':filesize,'protection':initprot})
        elif command==5:
            if size<288 or entry is not None:raise ValueError('Missing/duplicate ARM64 thread state')
            flavor,words=struct.unpack_from('<II',blob,offset+8)
            if (flavor,words)!=(6,68):raise ValueError('Unexpected ARM64 thread state flavor/count')
            entry=struct.unpack_from('<Q',blob,offset+16+32*8)[0]
        offset+=size
    if offset!=32+command_bytes or not segments:raise ValueError('Invalid Mach-O command inventory')
    ordered=sorted(segments,key=lambda x:x['vm'])
    for first,second in zip(ordered,ordered[1:]):
        if first['vm']+first['bytes']>second['vm']:raise ValueError('Overlapping virtual segments')
    if entry is None or not any(s['vm']<=entry<s['vm']+s['bytes'] and s['protection']&4 for s in segments):raise ValueError('Entry not in executable segment')
    low,high=ordered[0]['vm'],max(s['vm']+s['bytes'] for s in ordered)
    if low<KERNEL_BASE+LINK_OFFSET:raise ValueError('Unexpected kernel virtual base')
    if not layout['allocation_hardware_tested'] and not allow_unqualified:raise ValueError('Candidate window has not passed allocation test')
    physical=int(layout['kernel']['start'],0);window=int(layout['kernel']['bytes'],0)
    if physical%0x02000000 or window%0x02000000 or window<=0 or physical+window!=int(layout['kernel']['end_exclusive'],0):raise ValueError('Invalid physical window geometry')
    payload=int(layout['payload']['start'],0);payload_size=int(layout['payload']['bytes'],0)
    if payload<physical+window and physical<payload+payload_size:raise ValueError('Kernel window overlaps payload')
    # Match xnuloader: align kernel end, reserve 64 KiB for the DT and one
    # 16 KiB boot_args page, then require another 64 MiB of working RAM.
    end=align(high-KERNEL_BASE)
    top=end+0x10000+PAGE
    required=top+0x04000000
    if required>window:raise ValueError('Kernel and loader working reserve do not fit window')
    return {'kernel_sha256':hashlib.sha256(blob).hexdigest(),'file_bytes':len(blob),'cpu_subtype':subtype,
      'mach_header_flags':hex(flags),'segments':[{**s,'vm':hex(s['vm'])} for s in segments],
      'entry_virtual':hex(entry),'entry_physical':hex(physical+entry-KERNEL_BASE),
      'loaded_start_physical':hex(physical+low-KERNEL_BASE),'loaded_end_physical':hex(physical+end),
      'window_start':hex(physical),'window_bytes':window,'top_of_kernel_data_without_ramdisk':hex(physical+top),
      'minimum_window_bytes_without_ramdisk':required,'bytes_beyond_static_data':window-top,
      'fits_early_test_window':True,'hardware_boot_tested':False,
      'allocation_hardware_tested':layout['allocation_hardware_tested'],
      'limitations':['No root RAM disk is accounted for in this early-test fit calculation',
        'Mach-O validity and allocation fit do not prove Oryon CPU compatibility or successful kernel handoff',
        'Loader must use the tested layout and platform, not the upstream QEMU/redwood defaults']}

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kernel',type=Path,required=True)
    parser.add_argument('--layout',type=Path,required=True)
    parser.add_argument('--report',type=Path,required=True)
    args=parser.parse_args()
    result=inspect(args.kernel.read_bytes(),json.loads(args.layout.read_text()))
    args.report.write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(result,indent=2))
