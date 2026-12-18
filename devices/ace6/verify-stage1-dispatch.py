"""Check the actual FD's minimal driver inventory and DXE dispatch closure.

This checks firmware data and declared protocol dependencies. It does not
execute driver entry points or qualify the hardware behavior of the image.
"""
import argparse
import hashlib
import lzma
from pathlib import Path
import struct
from uuid import UUID

SEC=UUID('9affb503-e643-4141-8b90-17e8588b1d35')
CORE=UUID('d6a2cb7f-6a18-4e2f-b43b-9920a733700a')
PCD=UUID('80cf7257-87ab-47f9-a3fe-d50b76d89541')
CPU=UUID('b8d9777e-d72a-451f-9bdb-bafb52a68415')
FB=UUID('dcfd1e6d-788d-4ffc-8e1b-ca2f75651a92')
DIAG=UUID('f7864209-e461-4f5f-9d57-a917237c3cb7')
APRIORI=UUID('fc510ee7-ffdc-11d4-bd41-0080c73c8881')
LZMA=UUID('ee4e5898-3914-4259-9d6e-dc7bd79403cf')
# Protocols installed by these specific pinned upstream driver entry points.
PROVIDES={PCD:{UUID('13a3f0f6-264a-3ef0-f2e0-dec512342f34'),
               UUID('11b34006-d85b-4d0a-a290-d5a571310ef7')},
          CPU:{UUID('26baccb1-6f42-11d4-bce7-0080c73c8881')},
          FB:{UUID('9042a9de-23dc-4a38-96fb-7aded080516a')},DIAG:set()}

def align(value,n):return (value+n-1)//n*n
def guid(data):return UUID(bytes_le=data)

def files(volume):
    if volume[40:44]!=b'_FVH':raise ValueError('Missing FV signature')
    length=struct.unpack_from('<Q',volume,32)[0]
    if length!=len(volume):raise ValueError('FV size differs')
    at=align(struct.unpack_from('<H',volume,48)[0],8)
    out={}
    while at+24<=length and volume[at:at+24]!=b'\xff'*24:
        header=volume[at:at+24]
        size=int.from_bytes(header[20:23],'little')
        header_size=24
        if header[19]&1:
            # PI EFI_FFS_FILE_HEADER2: Size[3] must be zero, then UINT64 ExtendedSize.
            if size or at+32>length:raise ValueError('Invalid extended FFS header')
            size=struct.unpack_from('<Q',volume,at+24)[0];header_size=32
        if size<header_size or at+size>length:raise ValueError('Unsupported or invalid FFS size')
        if header[18]==0xf0:
            # GenFv may store the FV extended header inside a PAD file.
            at=align(at+size,8)
            continue
        name=guid(header[:16])
        if name in out:raise ValueError('Duplicate FFS GUID')
        out[name]=(header[18],volume[at+header_size:at+size])
        at=align(at+size,8)
    return out

def sections(data):
    at=0
    while at+4<=len(data):
        size=int.from_bytes(data[at:at+3],'little')
        header_size=4
        if size==0xffffff:
            # PI EFI_COMMON_SECTION_HEADER2: UINT32 ExtendedSize after Type.
            if at+8>len(data):raise ValueError('Truncated extended section header')
            size=struct.unpack_from('<I',data,at+4)[0];header_size=8
        if size<header_size or at+size>len(data):raise ValueError('Unsupported or invalid section size')
        yield data[at+3],data[at+header_size:at+size],data[at:at+size]
        at=align(at+size,4)
    if data[at:].strip(b'\0'):raise ValueError('Unexpected section trailing data')

def only_section(data,kind):
    found=[body for typ,body,raw in sections(data) if typ==kind]
    if len(found)!=1:raise ValueError(f'Expected one section of type {kind:#x}')
    return found[0]

def ready(expression,protocols):
    stack=[];at=0
    while at<len(expression):
        op=expression[at];at+=1
        if op==2:
            if at+16>len(expression):raise ValueError('Truncated DEPEX GUID')
            stack.append(guid(expression[at:at+16]) in protocols);at+=16
        elif op in (3,4):
            if len(stack)<2:raise ValueError('Invalid DEPEX stack')
            b,a=stack.pop(),stack.pop();stack.append(a and b if op==3 else a or b)
        elif op==5:
            if not stack:raise ValueError('Invalid DEPEX NOT')
            stack[-1]=not stack[-1]
        elif op in (6,7):stack.append(op==6)
        elif op==8:
            if at!=len(expression) or len(stack)!=1:raise ValueError('Invalid DEPEX END')
            return stack[0]
        else:raise ValueError(f'Unsupported DEPEX opcode {op:#x}')
    raise ValueError('Missing DEPEX END')

EARLY_LOADER=UUID('6761479b-9b11-4a3c-bc80-afc55fc2e632')
EARLY_PAYLOAD=UUID('d7e389f2-245d-4e69-991f-c5a1f7c205d6')

def verify_launch_stamp(image,expected):
    marker=b'ACE6TGT1'
    if image.count(marker)!=1:raise ValueError('Missing/duplicate compiled launch target stamp')
    at=image.index(marker)+len(marker)
    if at+8>len(image):raise ValueError('Truncated compiled launch target stamp')
    actual=struct.unpack_from('<Q',image,at)[0]
    if actual!=expected:raise ValueError(f'Compiled checkpoint {actual} differs from requested {expected}')
    return actual

def verify_window_stamp(image,expanded_ram=False,ram_root=False):
    if ram_root and not expanded_ram: raise ValueError('RAM root requires expanded profile')
    marker=b'ACE6WIN1'
    end=0xA80000000 if expanded_ram else 0x940000000
    version=4 if ram_root else 3 if expanded_ram else 2
    expected=struct.pack('<5Q',0x314E495736454341,0x900000000,end,0x3448434E554C3641 if ram_root else 0x3348434E554C3641 if expanded_ram else 0x3248434E554C3641,version)
    if image.count(marker)!=1 or image.count(expected)!=1:
        raise ValueError('Compiled high-window geometry or ABI differs')
    return {'start':hex(0x900000000),'end_exclusive':hex(end),'abi_version':version}

def verify(fd,early_loader=None,early_payload=None,expected_checkpoint=None,high_ram=False,expanded_ram=False,ram_root=False):
    if ram_root and not expanded_ram: raise ValueError('RAM root requires expanded profile')
    if expanded_ram and not high_ram: raise ValueError('Expanded RAM requires explicit high-profile verification')
    outer=files(fd)
    if SEC not in outer:raise ValueError('SEC module missing')
    containers=[data for typ,data in outer.values() if typ==0x0b]
    if len(outer)!=2 or len(containers)!=1:raise ValueError('Unexpected outer FFS inventory')
    wrappers=[raw for typ,body,raw in sections(containers[0]) if typ==2]
    if len(wrappers)!=1:raise ValueError('Expected one guided wrapper')
    wrapper=wrappers[0]
    if guid(wrapper[4:20])!=LZMA:raise ValueError('Unexpected guided decoder GUID')
    offset,attributes=struct.unpack_from('<HH',wrapper,20)
    if offset<24 or offset>=len(wrapper) or attributes!=1:raise ValueError('Invalid guided section metadata')
    decoded=lzma.decompress(wrapper[offset:],format=lzma.FORMAT_ALONE)
    inner=files(only_section(decoded,0x17))
    if APRIORI not in inner:raise ValueError('Missing PCD bootstrap APRIORI: PcdDxe would wait for its own protocol')
    expected={CORE,PCD,CPU,FB,DIAG,APRIORI}
    if early_loader is not None and early_payload is not None:
        expected|={EARLY_LOADER,EARLY_PAYLOAD}
    if set(inner)!=expected:raise ValueError('Unexpected inner FFS inventory: '+str(set(inner)^expected))
    if early_loader is not None and early_payload is not None:
        for name,data in ((EARLY_LOADER,early_loader),(EARLY_PAYLOAD,early_payload)):
            if inner[name][0]!=2 or only_section(inner[name][1],0x19)!=data:
                raise ValueError('Early asset FFS type or contents differ: '+str(name))
    launch_checkpoint=None
    if expected_checkpoint is not None:
        launch_checkpoint=verify_launch_stamp(only_section(inner[DIAG][1],0x10),expected_checkpoint)
    high_window=None
    if high_ram:
        if early_loader is None: raise ValueError('High profile requires exact loader bytes')
        high_window=verify_window_stamp(only_section(inner[DIAG][1],0x10),expanded_ram,ram_root)
        if verify_window_stamp(early_loader,expanded_ram,ram_root)!=high_window: raise ValueError('Launcher/loader window mismatch')
    elif b'ACE6WIN1' in only_section(inner[DIAG][1],0x10):
        raise ValueError('High launcher requires explicit high-profile verification')
    apriori=only_section(inner[APRIORI][1],0x19)
    if len(apriori)%16:raise ValueError('Invalid APRIORI GUID list')
    order=[guid(apriori[i:i+16]) for i in range(0,len(apriori),16)]
    if order!=[PCD]:raise ValueError('Expected PCD-only bootstrap APRIORI')
    protocols=set();loaded=[]
    pending={module:only_section(inner[module][1],0x13) for module in PROVIDES}
    for module in order:
        loaded.append(module);protocols.update(PROVIDES[module]);pending.pop(module)
    while pending:
        progressed=False
        for module,expression in list(pending.items()):
            if ready(expression,protocols):
                loaded.append(module);protocols.update(PROVIDES[module]);pending.pop(module);progressed=True
        if not progressed:raise ValueError('DXE dependency deadlock: '+', '.join(map(str,pending)))
    if loaded[-1]!=DIAG:raise ValueError('Diagnostic did not dispatch last')
    return {'fd_sha256':hashlib.sha256(fd).hexdigest(),
            'ffs_records':len(outer)+len(inner),'executable_modules':6,'launch_checkpoint':launch_checkpoint,
            'high_window':high_window,
            'apriori':[str(x) for x in order],'dispatch_order':[str(x) for x in loaded],
            'qualification':'Static dispatch closure only; driver entry-point success requires hardware validation'}

if __name__=='__main__':
    import json
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('fd',type=Path)
    parser.add_argument('--early-loader',type=Path)
    parser.add_argument('--early-payload',type=Path)
    parser.add_argument('--checkpoint',type=int)
    parser.add_argument('--high-ram',action='store_true')
    parser.add_argument('--expanded-ram',action='store_true')
    parser.add_argument('--ram-root',action='store_true')
    args=parser.parse_args()
    print(json.dumps(verify(args.fd.read_bytes(),args.early_loader.read_bytes() if args.early_loader else None,
        args.early_payload.read_bytes() if args.early_payload else None,args.checkpoint,args.high_ram,args.expanded_ram,args.ram_root),indent=2))
