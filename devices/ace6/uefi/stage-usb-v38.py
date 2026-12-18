"""USB firmware staging recipe invoked by stage-ram-firmware.py."""

import hashlib,importlib.util,json,shutil,struct,subprocess
port = w / 'devices/ace6'
assert subprocess.check_output(['git','-C',str(mu),'rev-parse','HEAD'],text=True).strip()=='8471e47f5248ebbffc2e6196b683204163efe155'
def load(name,path):
    s=importlib.util.spec_from_file_location(name,path);m=importlib.util.module_from_spec(s);s.loader.exec_module(m);return m
soc=load('soc',w/'tools/soc-args.py');stage=load('stage',port/'stage-uefi.py');pf=load('pf',port/'preflight.py')
fdt=device_info/'memory-audit-v38/device-tree.dtb';iomem=device_info/'memory-audit-v38/iomem.txt';blob=fdt.read_bytes();nodes=soc.nodes_of(blob)
assert b'qcom,sun'+bytes(1) in nodes['']['compatible']
assert pf.tuples(nodes,'/soc/ssusb@a600000')[0]==(0xa600000,0x100000)
for p in ['/soc/ssusb@a600000','/soc/ssusb@a600000/dwc3@a600000','/soc/hsphy@88e3000']:
    assert nodes[p].get('status',b'okay'+bytes(1)) in (b'okay'+bytes(1),b'ok'+bytes(1))
core='/soc/ssusb@a600000/dwc3@a600000';assert pf.tuples(nodes,core)==[(0xa600000,0xd93c)]
assert nodes[core]['maximum-speed']==b'high-speed'+bytes(1)
assert pf.tuples(nodes,'/soc/hsphy@88e3000')[0]==(0x88e3000,0x29c)
assert nodes['/soc/hsphy@88e3000']['compatible']==b'qcom,usb-m31-eusb2-phy'+bytes(1)
assert pf.tuples(nodes,'/soc/apps-smmu@15000000')==[(0x15000000,0x100000)]
assert nodes['/soc/apps-smmu@15000000']['compatible']==b'qcom,qsmmu-v500'+bytes(1)
assert 'qcom,ignore-numpagendxb' not in nodes['/soc/apps-smmu@15000000']
iommu_ph,sid,flags=struct.unpack('>3I',nodes[core]['iommus']);assert sid==0x40 and flags==0 and nodes['/soc/apps-smmu@15000000']['phandle']==struct.pack('>I',iommu_ph)
layout=json.loads((device_info/'xbl-config-layout.json').read_text());regions=stage.memory_regions(layout,nodes)
requirements=[('Usb_GCC',0x100000,0x1f5000),('Usb_DWC3',0xa600000,0xe000),('Usb_M31_PHY',0x88e3000,0x1000),('Usb_SMMU_Read',0x15000000,0x100000),('Usb_QSCRATCH',0xa6f8000,0x1000)]
for name,base,size in requirements:
    overlap=[r for r in regions if pf.overlaps(base,size,r['address'],r['bytes'])]
    if overlap:
        assert len(overlap)==1 and overlap[0]['address']<=base and base+size<=overlap[0]['address']+overlap[0]['bytes'] and overlap[0]['cache']=='NS_DEVICE', 'Unsafe MMIO coverage: '+name
    else:
        for n in nodes:
            if n.startswith('/reserved-memory/'):assert not any(pf.overlaps(base,size,a,s) for a,s in pf.tuples(nodes,n)),name+' overlaps reservation'
        regions.append(dict(name=name,address=base,bytes=size,hob='AddDev',resource_type=1,attributes=0x400,memory_type=11,cache='NS_DEVICE'))
if expanded_map is None:
    regions = stage.add_ram_map_probe(regions, nodes, iomem.read_text(), 0x180000000)
    offset = struct.unpack_from('>I', blob, 16)[0]
    while True:
        address, size = struct.unpack_from('>QQ', blob, offset)
        offset += 16
        if (address, size) == (0, 0):
            break
        assert not (size and address < 0xa80000000 and 0x900000000 < address + size), 'FDT reserve map overlaps high RAM'
else:
    regions = expanded_map(device_info, regions, nodes, iomem, blob, stage, soc)
target=mu/'Platforms/OnePlus/ace6UsbPkg';shutil.copytree(port/'uefi/files/ace6Pkg',target,dirs_exist_ok=True);shutil.copytree(port/'uefi/files/ace6UsbPkg',target,dirs_exist_ok=True)
source=mu/'Silicon/Samsung/SamsungPkg';generic=source/'Drivers/UsbfnDwc3Dxe';driver=target/'UsbFn';driver.mkdir(exist_ok=True)
copied={}
for p in generic.iterdir():
    if p.is_file():shutil.copyfile(p,driver/p.name);copied[str(p.relative_to(mu))]=hashlib.sha256(p.read_bytes()).hexdigest()
(target/'Include/Device').mkdir(parents=True,exist_ok=True);(target/'Include/Library').mkdir(exist_ok=True)
shutil.copyfile(source/'Include/Device/Dwc3.h',target/'Include/Device/Dwc3.h')
lib=(source/'Include/Library/PlatformUsbfnLib.h').read_text();lib=lib.replace('#endif /* _PLATFORM_USBFN_LIB_H_ */','VOID UsbfnPlatformDriverStatus (EFI_STATUS Status);'+chr(10)+'VOID UsbfnPlatformEvent (UINT32 Event);'+chr(10)+'#endif /* _PLATFORM_USBFN_LIB_H_ */')
(target/'Include/Library/PlatformUsbfnLib.h').write_text(lib)
# Microsoft OS 1.0 REG_SZ interface property, matching AOSP fastboot's class ID.
property_name=('DeviceInterfaceGUID'+chr(0)).encode('utf-16le')
property_value=('{F72FE0D4-CBCB-407D-8814-9ED673D0DD6B}'+chr(0)).encode('utf-16le')
property_size=14+len(property_name)+len(property_value)
properties=struct.pack('<IHHH',10+property_size,0x100,5,1)+struct.pack('<IIH',property_size,1,len(property_name))+property_name+struct.pack('<I',len(property_value))+property_value
assert len(properties)==142
(target/'Include/WindowsUsbProperties.h').write_text('STATIC CONST UINT8 MsProperties[] = {'+','.join(hex(x) for x in properties)+'};'+chr(10))
text=(driver/'UsbfnDwc3Dxe.c').read_text();begin=text.index('STATIC'+chr(10)+'VOID'+chr(10)+'Dwc3BuildSerialNumber');end=text.index('STATIC'+chr(10)+'EFI_STATUS'+chr(10)+'Dwc3ValidateEndpoint',begin);text=text[:begin]+text[end:]
text=text.replace('#include <Protocol/EFIChipInfo.h>','').replace('L"Samsung Exynos Device"','L"Ace6 RAM USB"').replace('L"Mu-Silicium"','L"HakiOS"').replace('L"0123456789ABCDEF"','L"ACE6RAM01"').replace('  Dwc3BuildSerialNumber ();','').replace('  Dwc3BuildSerialNumber();','')
begin=text.index('InitUsbfnDwc3Driver (');head,tail=text[:begin],text[begin:]
old='    FreePool (Dev);'+chr(10)+'    return Status;';assert tail.count(old)==1
tail=tail.replace(old,'    FreePool (Dev);'+chr(10)+'    UsbfnPlatformDriverStatus (Status);'+chr(10)+'    return EFI_SUCCESS;')
old='Failure:'+chr(10)+'  Dwc3FreeResources (Dev);'+chr(10)+chr(10)+'  return Status;';assert tail.count(old)==1
tail=tail.replace(old,'Failure:'+chr(10)+'  Dwc3FreeResources (Dev);'+chr(10)+'  UsbfnPlatformDriverStatus (Status);'+chr(10)+'  return EFI_SUCCESS;')
old='  return EFI_SUCCESS;'+chr(10)+chr(10)+'Failure:';assert tail.count(old)==1
tail=tail.replace(old,'  UsbfnPlatformDriverStatus (EFI_SUCCESS);'+chr(10)+old)
(driver/'UsbfnDwc3Dxe.c').write_text(head+tail)
text=(driver/'Dwc3Core.c').read_text();begin=text.index('STATIC'+chr(10)+'EFI_STATUS'+chr(10)+'Dwc3SoftReset');end=text.index('STATIC'+chr(10)+'VOID'+chr(10)+'Dwc3PhyInterfaceSetup',begin)
reset='''STATIC
EFI_STATUS
Dwc3SoftReset (IN DWC3_DEV *Dev)
{
  UINT32 Register = MmioRead32 (Dev->Base + DWC3_DCTL);
  MmioWrite32 (Dev->Base + DWC3_DCTL, Register & ~DWC3_DCTL_RUN_STOP);
  UINT32 Timeout;
  for (Timeout = 0; Timeout < DWC3_RUNSTOP_TIMEOUT_US; Timeout++) {
    if (MmioRead32 (Dev->Base + DWC3_DSTS) & DWC3_DSTS_DEVCTRLHLT) break;
    gBS->Stall (1);
  }
  if (Timeout == DWC3_RUNSTOP_TIMEOUT_US) return EFI_TIMEOUT;
  Register = MmioRead32 (Dev->Base + DWC3_DCTL);
  MmioWrite32 (Dev->Base + DWC3_DCTL, Register | DWC3_DCTL_CSFTRST);
  for (Timeout = 0; Timeout < DWC3_RESET_TIMEOUT_US; Timeout++) {
    if (!(MmioRead32 (Dev->Base + DWC3_DCTL) & DWC3_DCTL_CSFTRST)) {
      if (Dev->IsUsb31) gBS->Stall (50000);
      return EFI_SUCCESS;
    }
    gBS->Stall (1);
  }
  return EFI_TIMEOUT;
}

'''.replace(chr(10)+'+',chr(10))
text=text[:begin]+reset+text[end:];assert text.count('Register &= ~DWC3_GCTL_DSBLCLKGTNG;')==1
text=text.replace('Register &= ~DWC3_GCTL_DSBLCLKGTNG;','Register |= DWC3_GCTL_DSBLCLKGTNG; // Sun DT: snps,disable-clk-gating')
(driver/'Dwc3Core.c').write_text(text)
text=(driver/'UsbfnDwc3Dxe.inf').read_text().replace('SamsungPkg/SamsungPkg.dec','ace6UsbPkg/ace6.dec')
text=chr(10).join(line for line in text.splitlines() if 'gEfiChipInfoProtocolGuid' not in line)+chr(10)
text=text.replace('[Depex]'+chr(10)+'  TRUE','[Depex]'+chr(10)+'  gEfiCpuArchProtocolGuid AND gEfiGraphicsOutputProtocolGuid AND gEfiMetronomeArchProtocolGuid')
(driver/'UsbfnDwc3Dxe.inf').write_text(text)
dec='''[Defines]
  DEC_SPECIFICATION = 0x00010005
  PACKAGE_NAME = Ace6UsbPkg
  PACKAGE_GUID = 3A652E50-95C1-4382-BDD0-A66B2C4B8135
  PACKAGE_VERSION = 0.1
[Includes]
  Include
[LibraryClasses]
  PlatformUsbfnLib|Include/Library/PlatformUsbfnLib.h
[Protocols]
  gAce6UsbReportProtocolGuid = { 0xb14bdac8, 0x1f22, 0x4eef, { 0x8a, 0x85, 0xa5, 0x40, 0x6c, 0x35, 0x75, 0x35 } }
'''.replace(chr(10)+'+',chr(10));(target/'ace6.dec').write_text(dec)
extra='''  EmbeddedPkg/MetronomeDxe/MetronomeDxe.inf
  ace6UsbPkg/UsbFn/UsbfnDwc3Dxe.inf
  ace6UsbPkg/UsbRam/UsbRam.inf'''.replace(chr(10)+'+',chr(10))
for name in ['ace6.dsc','ace6.fdf']:
    text=(target/name).read_text().replace('ace6Pkg','ace6UsbPkg').replace('PLATFORM_NAME = ace6','PLATFORM_NAME = ace6Usb')
    old=('INF ' if name.endswith('fdf') else '')+'ace6UsbPkg/Diagnostic/Diagnostic.inf'
    replacement=chr(10).join(('INF '+s.strip() if name.endswith('fdf') else s) for s in extra.splitlines())
    assert text.count(old)==1;text=text.replace(old,replacement)
    if name.endswith('dsc'):text=text.replace('[LibraryClasses]','[LibraryClasses]'+chr(10)+'  PlatformUsbfnLib|ace6UsbPkg/Library/PlatformUsbfnLib/PlatformUsbfnLib.inf')
    (target/name).write_text(text)
common=(mu/'Silicon/Silicium/SiliciumPkg/SiliciumPkg.dsc.inc').read_text().splitlines();stop=next(i for i,line in enumerate(common) if line.strip()=='[Components]');lines=[];skip=False
for line in common[:stop]:
    if line.strip()=='[PcdsDynamicExDefault]':skip=True;continue
    if line.strip().startswith('['):skip=False
    if not skip:lines.append(line)
(target/'Include/Silicium-stage1.dsc.inc').write_text(chr(10).join(lines)+chr(10))
lines=['#include <Library/MemoryMapLib.h>','STATIC EFI_MEMORY_REGION_DESCRIPTOR Regions[] = {']
for r in regions:lines.append('  {"%s", 0x%XULL, 0x%XULL, %s, 0x%X, 0x%XULL, 0x%X, %s},' % (r['name'],r['address'],r['bytes'],r['hob'],r['resource_type'],r['attributes'],r['memory_type'],r['cache']))
lines+=['};','VOID GetMemoryMap (EFI_MEMORY_REGION_DESCRIPTOR **Map, UINT8 *Count) { *Map = Regions; *Count = ARRAY_SIZE (Regions); }']
(target/'Library/MemoryMapLib/MemoryMapLib.c').write_text(chr(10).join(lines)+chr(10))
report={'profile':'ace6-usb-v38','source_fdt_sha256':hashlib.sha256(blob).hexdigest(),'source_iomem_sha256':hashlib.sha256(iomem.read_bytes()).hexdigest(),
 'regions':regions,'copied_generic_source_sha256':copied,'source_revision':'8471e47f5248ebbffc2e6196b683204163efe155',
 'no_vendor_binaries':True,'xnu_included':False,'usb_core':hex(0xa600000),'usb_stream_id':0x40,'usb_speed':'high-speed',
 'external_phy_reset_or_gcc_writes':False,'qscratch_clock_and_session_writes':True,'smmu_config_writes':False,'runtime_inherited_gate_required':True,'hardware_tested':False}
(target/'usb-layout.json').write_text(json.dumps(report,indent=2)+chr(10));print('Staged isolated USB package with',len(regions),'regions; no vendor modules/XNU')

ep=driver/'Dwc3Endpoint.c';text=ep.read_text();marker='    if (Dev->EventTraceBudget != 0) {';assert text.count(marker)==1;text=text.replace(marker,'    UsbfnPlatformEvent (Event);'+chr(10)+marker);ep.write_text(text)
