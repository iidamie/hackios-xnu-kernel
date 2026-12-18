"""Flatten the frozen, licensed DWC3 code and adapt only its host bindings."""
from pathlib import Path
import hashlib,json,re
p=Path(__file__).resolve().parent;raw=p/'dwc3'
manifest=json.loads((raw/'source-manifest.json').read_text())
for f in manifest['files']:assert hashlib.sha256((raw/f['file']).read_bytes()).hexdigest()==f['sha256'],f['file']
def clean(s):
 s=re.sub(r'^\s*#include[^\n]*\n','',s,flags=re.M)
 return re.sub(r'^\s*#pragma once[^\n]*\n','',s,flags=re.M)
text='// Generated from frozen Mu/EDK2 open sources. Licenses and hashes: usb/dwc3/.\n'
for bit in range(64):text+=f'#define BIT{bit} (1'+('U' if bit<32 else 'ULL')+f' << {bit})\n'
for name in ['Usb.h','UsbIo.h','UsbFunctionIo.h','PlatformUsbfnLib.h','Dwc3.h','UsbfnDwc3Dxe.h']:
 text+='\n// ---- '+name+' ----\n'+clean((raw/name).read_text())
text+='''
static DWC3_DEV xu_static_device;
static EFI_USBFN_IO_PROTOCOL *xu_protocol;
static EFI_STATUS xu_driver_status;
static struct ace6_usb_dma_pool xu_dma_pool;
static VOID *AllocateAlignedPages(UINTN pages,UINTN alignment){
 VOID *p=ace6_usb_dma_alloc(&xu_dma_pool,pages,alignment);if(p)ZeroMem(p,pages*4096);return p;
}
static VOID FreeAlignedPages(VOID *p,UINTN pages){(void)ace6_usb_dma_free(&xu_dma_pool,p,pages);}
#define FreePool(p) ((VOID)(p))
'''
core=clean((raw/'Dwc3Core.c').read_text())
start=core.index('VOID *\nDwc3AllocateDmaBuffer');end=core.index('STATIC UINT32 Ace6ResetRead',start)
replacement='''VOID *Dwc3AllocateDmaBuffer(UINTN Size,EFI_PHYSICAL_ADDRESS *PhysicalAddress){
 if(!Size||Size>ACE6_XUSB_DMA_BYTES)return NULL;
 VOID *p=AllocateAlignedPages(EFI_SIZE_TO_PAGES(Size),SIZE_4KB);
 if(p&&PhysicalAddress)*PhysicalAddress=ace6_usb_dma_physical(&xu_dma_pool,p,Size);return p;
}
VOID Dwc3FreeDmaBuffer(VOID *p,UINTN Size){if(p&&Size)FreeAlignedPages(p,EFI_SIZE_TO_PAGES(Size));}
\n'''
core=core[:start]+replacement+core[end:]
main=clean((raw/'UsbfnDwc3Dxe.c').read_text())
main=main.replace('L"','u"').replace("L'","u'")
main=main.replace('u"ACE6RAM01"','u"ACE6XNU01"').replace('u"Ace6 RAM USB"','u"Ace6 XNU USB debug"')
old='  Dev = AllocateZeroPool (sizeof (DWC3_DEV));';assert main.count(old)==1
main=main.replace(old,'  Dev = &xu_static_device;ZeroMem(Dev,sizeof(*Dev));')
old='  Status = gBS->InstallMultipleProtocolInterfaces (&Dev->Handle,\n                                                   &gEfiUsbFunctionIoProtocolGuid, &Dev->UsbfnIo,\n                                                   NULL);'
assert main.count(old)==1;main=main.replace(old,'  xu_protocol=&Dev->UsbfnIo;Status=EFI_SUCCESS;')
main=main.replace('UsbfnPlatformDriverStatus (Status);\n    return EFI_SUCCESS;','UsbfnPlatformDriverStatus (Status);\n    return Status;')
main=main.replace('UsbfnPlatformDriverStatus (Status);\n  return EFI_SUCCESS;','UsbfnPlatformDriverStatus (Status);\n  return Status;')
old='  if (TrbLength != 0 && DmaBuffer == Buffer) {';assert main.count(old)==1
main=main.replace(old,'  UINT64 DmaPhysical=ace6_usb_dma_physical(&xu_dma_pool,DmaBuffer,TrbLength);\n  if(!DmaPhysical)return EFI_INVALID_PARAMETER;\n'+old)
assert main.count('(UINT64)(UINTN)DmaBuffer')==1
main=main.replace('(UINT64)(UINTN)DmaBuffer','DmaPhysical')
for name,body in [('Dwc3Core.c',core),('Dwc3Endpoint.c',clean((raw/'Dwc3Endpoint.c').read_text())),('UsbfnDwc3Dxe.c',main)]:
 text+='\n// ---- '+name+' (XNU host bindings) ----\n'+body
# Keep all generic exported names local to this device's namespace.
text=text.replace('Dwc3','Ace6XnuDwc3')
assert 'gBS->' not in text.replace('gBS->Stall','') and 'gDS->' not in text
out=p/'GeneratedDwc3.inc';out.write_text(text)
report=dict(output='usb/GeneratedDwc3.inc',sha256=hashlib.sha256(out.read_bytes()).hexdigest(),
 source_manifest_sha256=hashlib.sha256((raw/'source-manifest.json').read_bytes()).hexdigest(),
 transformations=['preserve V48 gated reset','fixed private DMA pool','VA to owned PA for every data transfer','no firmware services','device namespace','normal error propagation'])
(p/'generated-source.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))
