#!/usr/bin/env python3
"""Create and verify a private Android v4 RAM-boot image; never invoke fastboot.

Contains this unit's runtime DTB. Keep the output private, outside source control.
Requires a separately built stage-1 FD and the pinned Mu-Silicium BootShim source.
"""
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import zlib

FD_BASE=0xa7000000
FD_SIZE=0x400000
PAGE=4096
SOURCE_REV='8471e47f5248ebbffc2e6196b683204163efe155'


def sha(data):return hashlib.sha256(data).hexdigest()
def align(size):return (size+PAGE-1)//PAGE*PAGE


def verify(image,shim,firmware,dtb):
    if len(image)<PAGE or image[:8]!=b'ANDROID!':raise ValueError('Bad Android boot header')
    kernel_size,ramdisk_size,os_version,header_size=struct.unpack_from('<4I',image,8)
    version=struct.unpack_from('<I',image,40)[0]
    signature=struct.unpack_from('<I',image,1580)[0]
    if (ramdisk_size,os_version,header_size,version,signature)!=(0,0,1584,4,0):raise ValueError('Unexpected v4 header fields')
    if image[24:40].strip(b'\0') or image[1584:PAGE].strip(b'\0') or image[44:1580].strip(b'\0'):raise ValueError('Unexpected reserved fields, boot command line or header padding')
    if len(image)!=PAGE+align(kernel_size) or image[PAGE+kernel_size:].strip(b'\0'):raise ValueError('Invalid boot image size or padding')
    decoder=zlib.decompressobj(31)
    payload=decoder.decompress(image[PAGE:PAGE+kernel_size])+decoder.flush()
    if not decoder.eof or decoder.unused_data!=dtb:raise ValueError('Appended DTB or gzip member differs')
    if payload!=shim+firmware:raise ValueError('Uncompressed firmware payload differs')
    if len(shim)<64 or shim[56:60]!=b'ARM\x64':raise ValueError('Missing ARM64 image header')
    if struct.unpack_from('<Q',shim,8)[0]!=FD_BASE:raise ValueError('Wrong shim FD base')
    if struct.unpack_from('<Q',shim,16)[0]!=len(payload):raise ValueError('ARM64 image size must include the shim')
    if len(firmware)!=FD_SIZE:raise ValueError('Unexpected FD size')
    if dtb[:4]!=b'\xd0\x0d\xfe\xed' or struct.unpack_from('>I',dtb,4)[0]!=len(dtb):raise ValueError('Invalid appended FDT')
    if firmware[40:44]!=b'_FVH':raise ValueError('Missing root firmware-volume header')
    fv_length=struct.unpack_from('<Q',firmware,32)[0]
    fv_header=struct.unpack_from('<H',firmware,48)[0]
    if fv_length!=FD_SIZE or fv_header%2 or fv_header>len(firmware):raise ValueError('Invalid firmware-volume geometry')
    if sum(struct.unpack('<'+'H'*(fv_header//2),firmware[:fv_header]))&0xffff:raise ValueError('Invalid firmware-volume checksum')
    branch=struct.unpack_from('<I',firmware,0)[0]
    if branch&0xfc000000!=0x14000000:raise ValueError('Missing AArch64 firmware entry branch')
    entry=(branch&0x3ffffff)*4
    if entry&(1<<27):entry-=1<<28
    if not 0<=entry<len(firmware):raise ValueError('Firmware entry branch outside the FD')
    return dict(header_version=version,header_bytes=header_size,kernel_bytes=kernel_size,
                ramdisk_bytes=0,signature_bytes=0,shim_bytes=len(shim),fd_bytes=len(firmware),
                uncompressed_bytes=len(payload),dtb_bytes=len(dtb),image_bytes=len(image),
                image_sha256=sha(image),fd_sha256=sha(firmware),dtb_sha256=sha(dtb),
                fd_base=hex(FD_BASE),fd_entry_rva=hex(entry),structural_verification_passed=True,hardware_tested=False)


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--mu',type=Path,required=True)
    ap.add_argument('--fd',type=Path,required=True)
    ap.add_argument('--fdt',type=Path,required=True)
    ap.add_argument('--output',type=Path,required=True)
    ap.add_argument('--purpose',choices=('diagnostic','loader-selftest','kernel-checkpoint','userspace-probe','ram-root-boot','usb-transfer','usb-full-boot','usb-ram-root'),default='diagnostic')
    args=ap.parse_args()
    if args.output.exists():raise SystemExit('Output exists; choose a new image path')
    revision=subprocess.check_output(['git','-C',str(args.mu),'rev-parse','HEAD'],text=True).strip()
    if revision!=SOURCE_REV:raise SystemExit('Unexpected BootShim source revision')
    source=(args.mu/'BootShim/BootShim.S').read_text()
    marker='.quad FD_SIZE         /* Image Size */'
    if source.count(marker)!=1:raise SystemExit('Unexpected BootShim header; re-audit size calculation')
    # ARM64 image_size describes the complete decompressed image, not just FD.
    source=source.replace(marker,'.quad FD_SIZE + (_Payload - _Head) /* Complete decompressed Image Size */')
    args.output.parent.mkdir(parents=True,exist_ok=True)
    work=args.output.parent/(args.output.stem+'-packaging')
    work.mkdir(exist_ok=False)
    asm,obj,binfile=work/'BootShim.S',work/'BootShim.elf',work/'BootShim.bin'
    asm.write_text(source)
    subprocess.run(['clang','--target=aarch64-linux-gnu','-c',str(asm),'-o',str(obj),
                    '-DREQUIRES_KERNEL_HEADER=1',f'-DFD_BASE={FD_BASE:#x}',f'-DFD_SIZE={FD_SIZE:#x}'],check=True)
    subprocess.run(['llvm-objcopy','-O','binary',str(obj),str(binfile)],check=True)
    shim,firmware,dtb=binfile.read_bytes(),args.fd.read_bytes(),args.fdt.read_bytes()
    kernel=gzip.compress(shim+firmware,mtime=0)+dtb
    header=bytearray(PAGE)
    header[:8]=b'ANDROID!'
    struct.pack_into('<4I',header,8,len(kernel),0,0,1584)
    struct.pack_into('<I',header,40,4)
    image=bytes(header)+kernel+bytes(align(len(kernel))-len(kernel))
    result=verify(image,shim,firmware,dtb)
    with args.output.open('xb') as f:f.write(image)
    if args.output.read_bytes()!=image:raise ValueError('Boot image read-back mismatch')
    result['source_revision']=revision
    result['purpose']=args.purpose
    result['contains_xnu_payload']=args.purpose not in ('diagnostic','usb-transfer','usb-full-boot','usb-ram-root')
    result['xnu_entry_enabled']=args.purpose in ('kernel-checkpoint','userspace-probe','ram-root-boot','usb-full-boot','usb-ram-root')
    purpose={'diagnostic':'Diagnostic only: no XNU payload or OS boot manager.',
             'loader-selftest':'Contains XNU payload for loading only; checkpoint 999 returns without entering XNU.',
             'kernel-checkpoint':'Contains XNU payload; launcher requests an explicit early kernel checkpoint.',
             'userspace-probe':'Contains static raw-syscall hello as a RAM disk. PID1 intentionally exits to trigger panic/return; no iOS userland.',
             'ram-root-boot':'Contains a compact APFS root with project-owned persistent init and child; native verbose console requested; no Apple userland.',
             'usb-transfer':'USB device-mode RAM transfer test; no kernel payload or XNU entry.',
             'usb-full-boot':'USB download of sealed kernel/root and system images; explicit one-shot XNU handoff after USB quiescence.',
             'usb-ram-root':'USB download of an arm64e XNU payload and inline APFS root, with explicit one-shot handoff after USB quiescence.'}[args.purpose]
    result['notes']=[purpose,
                   ('USB Function IO and RAM service included; no storage, BDS or variable-service drivers.' if args.purpose in ('usb-transfer','usb-full-boot','usb-ram-root') else 'No storage, USB or variable-service drivers in the selected firmware volume.'),
                     ('The RAM log can be retrieved over USB after the loader returns.' if args.purpose == 'usb-ram-root' else 'Requires hardware keys to restart; no remote USB recovery from this diagnostic stage.'),
                     'Runtime DTB may contain device identity data; do not publish this image.',
                     'Framebuffer stride assumes panel width, as the reference SimpleFb implementation does; visual validation is pending.']
    args.output.with_suffix('.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(result,indent=2))


if __name__=='__main__':main()
