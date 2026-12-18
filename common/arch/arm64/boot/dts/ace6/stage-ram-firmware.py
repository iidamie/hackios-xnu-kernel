#!/usr/bin/env python3
"""Stage Ace 6's USB transport and common EFI loader in a dedicated Mu checkout."""

import argparse
import json
from pathlib import Path
import runpy
import struct


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"unexpected Ace 6 USB source: {old}")
    return text.replace(old, new, 1)


def expanded_map(device_info, regions, nodes, iomem, blob, stage, soc):
    """Check both captured Android maps before extending the USB service's window."""
    start, size = 0x8C0000000, 0x230000000
    second = device_info / "memory-audit-v66"
    live = (second / "device-tree.dtb").read_bytes()
    layout = json.loads((device_info / "xbl-config-layout.json").read_text())
    live_nodes = soc.nodes_of(live)
    stage.add_ram_map_probe(stage.memory_regions(layout, live_nodes), live_nodes,
                            (second / "iomem.txt").read_text(), size, base=start)
    for tree in (blob, live):
        offset = struct.unpack_from(">I", tree, 16)[0]
        while True:
            address, length = struct.unpack_from(">QQ", tree, offset)
            if (address, length) == (0, 0):
                break
            if length and address < start + size and start < address + length:
                raise ValueError(f"FDT reservation intersects expanded Ace 6 RAM: {address:#x}")
            offset += 16
    return stage.add_ram_map_probe(regions, nodes, iomem.read_text(), size, base=start)


def stage(workspace, device_info, mu, loader, expanded):
    runpy.run_path(
        str(workspace / "devices/ace6/uefi/stage-usb-v38.py"),
        init_globals={"w": workspace, "device_info": device_info, "mu": mu,
                      "expanded_map": expanded_map if expanded else None},
    )

    package = mu / "Platforms/OnePlus/ace6UsbPkg"
    includes = package / "Include"
    board = Path(__file__).resolve().parent
    handoff = (board.parents[1] / "ace6-ram-handoff.h").read_text()
    if expanded:
        handoff = "#define ACE6_RAMBOOT_EXPANDED 1\n" + handoff
    (includes / "ace6-ram-handoff.h").write_text(handoff)
    contract = includes / "UsbRamContract.h"
    text = contract.read_text()
    text = replace_once(text, "#define ACE6_USB_RAM_BASE 0x900000000ULL",
                        '#include "ace6-ram-handoff.h"\n#define ACE6_USB_RAM_BASE ACE6_RAM_WINDOW_BASE')
    text = replace_once(text, "#define ACE6_USB_RAM_BYTES 0x180000000ULL",
                        "#define ACE6_USB_RAM_BYTES ACE6_RAM_WINDOW_SIZE")
    contract.write_text(text)
    (package / "UsbRam/Ace6RamBoot.inc").write_bytes((board / "Ace6RamBoot.inc").read_bytes())
    assets = package / "Assets"
    assets.mkdir(exist_ok=True)
    (assets / "loader.efi").write_bytes(loader.read_bytes())
    fdf = package / "ace6.fdf"
    fdf.write_text(replace_once(fdf.read_text(), "[FV.FVMAIN_COMPACT]", """\
FILE FREEFORM = 5BF53E9E-ECD1-4F1C-AEF5-531280269004 {
  SECTION RAW = ace6UsbPkg/Assets/loader.efi
}

[FV.FVMAIN_COMPACT]"""))
    inf = package / "UsbRam/UsbRam.inf"
    text = replace_once(inf.read_text(), "  UsbRam.c\n", "  UsbRam.c\n  Ace6RamBoot.inc\n")
    text = replace_once(text, "  DxeServicesTableLib\n", "  DxeServicesLib\n  DxeServicesTableLib\n")
    text = replace_once(text, "[Protocols]\n",
                        "[Protocols]\n  gEfiLoadedImageProtocolGuid\n  gEfiGraphicsOutputProtocolGuid\n")
    inf.write_text(text)

    # Bring forward the device-mode reset from the verified V66 USB path.
    reset = package / "UsbFn/Dwc3Core.c"
    reset_header = workspace / "devices/ace6/uefi/files/ace6UsbPkg/Include/UsbCoreReset.h"
    (includes / reset_header.name).write_bytes(reset_header.read_bytes())
    text = replace_once(reset.read_text(), '#include "UsbfnDwc3Dxe.h"',
                        '#include "UsbfnDwc3Dxe.h"\n#include <Library/BaseLib.h>\n#include <UsbCoreReset.h>')
    begin = text.index("STATIC\nEFI_STATUS\nDwc3SoftReset")
    end = text.index("STATIC\nVOID\nDwc3PhyInterfaceSetup", begin)
    text = text[:begin] + """\
STATIC UINT32 Ace6ResetRead(UINT64 Address) { MemoryFence(); UINT32 Value = MmioRead32((UINTN)Address); MemoryFence(); return Value; }
STATIC VOID Ace6ResetWrite(UINT64 Address, UINT32 Value) { MemoryFence(); MmioWrite32((UINTN)Address, Value); MemoryFence(); }
STATIC VOID Ace6ResetDelay(UINT32 Us) { gBS->Stall(Us); }

STATIC EFI_STATUS
Dwc3SoftReset (IN DWC3_DEV *Dev)
{
  struct ace6_usb_reset Result;
  if (Dev->Base != ACE6_USB_CORE)
    return EFI_UNSUPPORTED;
  UINT32 Code = ace6_usb_core_reset(Ace6ResetRead, Ace6ResetWrite, Ace6ResetDelay,
                                  DWC3_RUNSTOP_TIMEOUT_US, DWC3_RESET_TIMEOUT_US, &Result);
  if (Code == UsbResetHaltTimeout || Code == UsbResetSoftTimeout)
    return EFI_TIMEOUT;
  if (Code != UsbResetReady)
    return EFI_DEVICE_ERROR;
  if (Dev->IsUsb31)
    gBS->Stall(50000);
  return EFI_SUCCESS;
}

""" + text[end:]
    reset.write_text(text)

    transport = package / "UsbRam/UsbRam.c"
    text = transport.read_text()
    edits = [
        ("STATIC EFI_STATUS Send(", '#include "Ace6RamBoot.inc"\n\nSTATIC EFI_STATUS Send('),
        ("if(!Configured||RxPending||Phase==Upload)",
         "if(!Configured||RxPending||Phase==Upload||BootRequested||RestartRequested)"),
        ("  if(UploadAt==BlobBytes)", "  if(UploadAt==(LogSelected?BootLogBytes:BlobBytes))"),
        ("CHUNK,BlobBytes-UploadAt", "CHUNK,(LogSelected?BootLogBytes:BlobBytes)-UploadAt"),
        ("Send((VOID *)(UINTN)(ACE6_USB_DATA_BASE+UploadAt),Bytes)",
         "Send(LogSelected?BootLog+UploadAt:(VOID *)(UINTN)(BlobAddress+UploadAt),Bytes)"),
        ("ACE6_USB_DATA_BASE+Received", "BlobAddress+Received"),
        ("BlobBytes=Total;FinalCrc", "BlobBytes=Total;if(RootTransfer)RootBytes+=Total;FinalCrc"),
        ("  if(ace6_usb_download(Rx,Bytes,&Requested)){", """\
  if(AsciiStrCmp(Cmd,"oem ramdisk")==0||AsciiStrCmp(Cmd,"oem ramdisk append")==0){
    AppendRoot=AsciiStrCmp(Cmd,"oem ramdisk append")==0;
    if(BootAttempted||(AppendRoot&&!RootBytes)){Reply("FAIL","cannot select RAM root");return;}
    RootNext=TRUE;Reply("OKAY","");return;
  }
  if(AsciiStrCmp(Cmd,"oem run")==0){
    if(BootAttempted||!PayloadReady()){Reply("FAIL","stage an arm64e XNUP first");return;}
    BootRequested=!EFI_ERROR(Reply("OKAY","USB will stop before XNU entry"));return;
  }
  if(AsciiStrCmp(Cmd,"oem log")==0){
    if(!BootLogBytes){Reply("FAIL","no returned log");return;}
    LogSelected=TRUE;Reply("OKAY","");return;
  }
  if(AsciiStrCmp(Cmd,"oem screenshot")==0){
    if(!SelectScreenshot()){Reply("FAIL","no returned framebuffer");return;}
    Reply("OKAY","");return;
  }
  if(AsciiStrCmp(Cmd,"oem reboot")==0){
    RestartRequested=!EFI_ERROR(Reply("OKAY",""));return;
  }
  if(ace6_usb_download(Rx,Bytes,&Requested)){
    if(!PrepareDownload(Requested)){Reply("FAIL","invalid RAM download size or state");return;}
    LogSelected=FALSE;"""),
        ('    if(AsciiStrCmp(Name,"version")==0)', """\
    if(AsciiStrCmp(Name,"boot-state")==0){
      if(!BootAttempted)Reply("OKAY","ready");
      else {AsciiSPrint(Text,sizeof(Text),"%r",BootStatus);Reply("OKAY",Text);}
    }
    else if(AsciiStrCmp(Name,"log-bytes")==0){
      AsciiSPrint(Text,sizeof(Text),"0x%Lx",(UINT64)BootLogBytes);Reply("OKAY",Text);
    }
    else if(AsciiStrCmp(Name,"screen")==0&&ShotFormat!=NULL){
      AsciiSPrint(Text,sizeof(Text),"%u %u %u %a",ShotWidth,ShotHeight,ShotStride,ShotFormat);Reply("OKAY",Text);
    }
    else if(AsciiStrCmp(Name,"root-bytes")==0){
      AsciiSPrint(Text,sizeof(Text),"0x%Lx",RootBytes);Reply("OKAY",Text);
    }
    else if(AsciiStrCmp(Name,"root-limit")==0){
      AsciiSPrint(Text,sizeof(Text),"0x%Lx",(UINT64)ACE6_RAM_ROOT_LIMIT);Reply("OKAY",Text);
    }
    else if(AsciiStrCmp(Name,"version")==0)"""),
        ('"ace6-ram-usb"', '"ace6-23g90-ramboot"'),
        ('else if(AsciiStrCmp(Name,"max-download-size")==0)Reply("OKAY","0xc0000000");',
         'else if(AsciiStrCmp(Name,"max-download-size")==0)Reply("OKAY",RootNext?"0xc0000000":"0x04000000");'),
        ('==0&&BlobValid){Phase=Upload;', '==0&&(LogSelected?BootLogBytes!=0:BlobValid)){Phase=Upload;'),
        ('"%08x",(UINT32)BlobBytes);Reply("DATA"', '"%08x",(UINT32)(LogSelected?BootLogBytes:BlobBytes));Reply("DATA"'),
        ("ACE6 USB RAM DRIVER V38; no XNU", "ACE6 23G90 RAM BOOT"),
        ("  if(!ClaimWindow()){", """\
  S=PrepareBoot(Image);
  if(EFI_ERROR(S)){Log("ACE6 EFI loader setup failed: %r\\r\\n",S);goto Halt;}
  if(!ClaimWindow()){"""),
        ('  S=Usb->ConfigureEnableEndpoints(Usb,&Device);Log("USB ConfigureEndpoints=', """\
  S=Usb->StopController(Usb);if(EFI_ERROR(S))goto Halt;
  S=Usb->StartController(Usb);if(EFI_ERROR(S))goto Halt;
  S=Usb->ConfigureEnableEndpoints(Usb,&Device);Log("USB ConfigureEndpoints="""),
        ("Configured=FALSE;RxPending=FALSE;TxPending=FALSE;BlobValid=FALSE;",
         "BootRequested=RestartRequested=RootNext=FALSE;RootBytes=0;Configured=FALSE;RxPending=FALSE;TxPending=FALSE;BlobValid=FALSE;"),
        ('Log("USB TX aborted/short', 'BootRequested=RestartRequested=FALSE;Log("USB TX aborted/short'),
        ("    if(DiagAt<ARRAY_SIZE", """\
    if(RestartRequested&&!TxPending&&!RxPending){
      RestartRequested=FALSE;
      RestartPhone();
      Log("PSCI SYSTEM_RESET returned without resetting the device.\\r\\n");
      Receive();
    }
    if(BootRequested&&!TxPending&&!RxPending){
      BootRequested=FALSE;
      BootStatus=HandoffBoot();
      Log("ACE6 RAM boot returned: %r, log bytes=%Lu\\r\\n",BootStatus,(UINT64)BootLogBytes);
      BlobValid=FALSE;Configured=FALSE;RxPending=FALSE;TxPending=FALSE;Phase=Command;
      S=Usb->StartController(Usb);if(EFI_ERROR(S))break;
      S=Usb->ConfigureEnableEndpoints(Usb,&Device);if(EFI_ERROR(S))break;
      LastActivity=ServiceStart=GetPerformanceCounter();DiagAt=0;
      continue;
    }
    if(DiagAt<ARRAY_SIZE"""),
    ]
    for old, new in edits:
        text = replace_once(text, old, new)
    transport.write_text(text)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workspace", required=True, type=Path)
    parser.add_argument("--device-info", required=True, type=Path)
    parser.add_argument("--mu", required=True, type=Path)
    parser.add_argument("--loader", required=True, type=Path)
    parser.add_argument("--expanded", action="store_true", help="use the audited 8.75 GiB window")
    args = parser.parse_args()
    stage(args.workspace.resolve(), args.device_info.resolve(), args.mu.resolve(), args.loader.resolve(), args.expanded)


if __name__ == "__main__":
    main()
