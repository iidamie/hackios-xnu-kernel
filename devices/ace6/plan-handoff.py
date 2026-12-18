"""Validate a photographed diagnostic map and propose an early-test RAM layout.

No device access or allocation occurs here. A plan is not a qualified XNU
handoff; the loader must still claim both ranges using AllocateAddress.
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path

HERE=Path(__file__).resolve().parent
spec=importlib.util.spec_from_file_location('ace6_preflight',HERE/'preflight.py')
preflight=importlib.util.module_from_spec(spec);spec.loader.exec_module(preflight)
ALIGN=0x02000000
PAYLOAD_BYTES=0x04000000

def number(value):return int(value,0) if isinstance(value,str) else int(value)
def align_up(value):return (value+ALIGN-1)//ALIGN*ALIGN
def contained(start,size,regions):return any(start>=lo and start+size<=lo+length for lo,length in regions)

def plan(screen,facts):
    if screen['runtime_fdt_sha256']!=facts['fdt_sha256']:raise ValueError('Screen/FDT provenance differs')
    if not screen['diagnostic_banner_visible'] or screen['current_el']!=1:raise ValueError('Unqualified diagnostic execution level')
    if screen['counter_hz']!=facts['timer_frequency']:raise ValueError('Counter frequency differs from runtime FDT')
    if screen['gop_status']!='Success' or screen['memory_map']['status']!='Success':raise ValueError('GOP or memory-map call failed')
    fb=screen['framebuffer'];fb_base=number(fb['base']);fb_bytes=number(fb['bytes'])
    if (fb['width'],fb['height'],fb['stride_pixels'])!=(1272,2800,1272):raise ValueError('Unexpected framebuffer geometry')
    if fb_bytes!=fb['stride_pixels']*fb['height']*4:raise ValueError('Framebuffer size does not match 32-bit geometry')
    splash=[(r['address'],r['bytes']) for r in facts['reserved_memory'] if r['path'].endswith('/splash_region')]
    if not contained(fb_base,fb_bytes,splash):raise ValueError('Framebuffer escapes original splash reservation')
    mmap=screen['memory_map']
    if mmap['descriptor_bytes']<40 or mmap['bytes']%mmap['descriptor_bytes']:raise ValueError('Invalid memory-map geometry')
    free=[(number(r['start']),number(r['pages'])*4096) for r in screen['free_regions']]
    if len(free)!=mmap['free_region_count'] or any(lo%4096 or size<=0 for lo,size in free):raise ValueError('Invalid free-region inventory')
    for i,(lo,size) in enumerate(free):
        if not contained(lo,size,facts['memory']):raise ValueError('Free region outside runtime RAM')
        for r in facts['reserved_memory']:
            if preflight.overlaps(lo,size,r['address'],r['bytes']):raise ValueError('Free region overlaps runtime reservation: '+r['path'])
        if any(preflight.overlaps(lo,size,b,n) for b,n in free[i+1:]):raise ValueError('Overlapping free regions')
    lo,length=max(free,key=lambda r:r[1])
    payload_base=align_up(lo)
    kernel_base=align_up(payload_base+PAYLOAD_BYTES)
    kernel_end=(lo+length)//ALIGN*ALIGN
    if kernel_end-kernel_base<0x08000000:raise ValueError('Insufficient early-test contiguous kernel RAM')
    kernel_bytes=kernel_end-kernel_base
    return {'qualification':'Candidate for allocation-only hardware test; no kernel or operating-system qualification',
      'source_fdt_sha256':facts['fdt_sha256'],'source_firmware_sha256':screen['firmware_image_sha256'],
      'free_bytes':sum(size for lo,size in free),'free_regions':[{'start':hex(lo),'bytes':hex(size),'end_exclusive':hex(lo+size)} for lo,size in free],
      'payload':{'start':hex(payload_base),'bytes':hex(PAYLOAD_BYTES),'end_exclusive':hex(payload_base+PAYLOAD_BYTES)},
      'kernel':{'start':hex(kernel_base),'bytes':hex(kernel_bytes),'end_exclusive':hex(kernel_end),'mib':kernel_bytes//0x100000},
      'allocation_hardware_tested':False,'kernel_handoff_tested':False,
      'limitations':['Both ranges must be claimed with AllocatePages(AllocateAddress) before use',
        'Only the minimal firmware DXE heap is currently usable; more physical RAM exists in the FDT',
        'This window is for early kernel bring-up, not a complete Darwin userspace',
        'The upstream resident-root path requires more than 896 MiB before accounting for the root image',
        'Loader payload address, Ace 6 platform selection, single-core handoff and log path still need adaptation']}

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--screen',type=Path,required=True)
    parser.add_argument('--fdt',type=Path,required=True)
    parser.add_argument('--uefi-image',type=Path,required=True)
    parser.add_argument('--report',type=Path,required=True)
    args=parser.parse_args()
    screen=json.loads(args.screen.read_text())
    result=plan(screen,preflight.inspect(args.fdt,args.uefi_image))
    result['screen_record_sha256']=hashlib.sha256(args.screen.read_bytes()).hexdigest()
    args.report.parent.mkdir(parents=True,exist_ok=True)
    args.report.write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(result,indent=2))

if __name__=='__main__':main()
