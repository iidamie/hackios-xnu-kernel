"""Generate the Ace 6 USB2 include used by the 23G90 kernel build."""

import argparse
from pathlib import Path
import re
import runpy


def add_console_snapshot(service, direct_return):
    marker = "STATIC VOID CommandPacket(UINTN Bytes)"
    if service.count(marker) != 1:
        raise ValueError("USB service command handler marker changed")
    service = service.replace(marker, '''
/* Blob is mapped as Device memory. Fill it using the USB shim's byte copy. */
STATIC UINT8 RuntimeLog[ACE6_XUSB_MAX_TRANSFER];
/* Consumed by the bulk IN completion handler under the USB worker lock. */
STATIC BOOLEAN RuntimeStopReplyPending;
''' + marker)
    if direct_return:
        service = add_direct_return(service, marker)

    marker = '  if(AsciiStrCmp(Cmd,"upload")==0&&BlobValid)'
    if service.count(marker) != 1:
        raise ValueError("USB service upload marker changed")
    service = service.replace(marker, '''
    if (AsciiStrCmp(Cmd, "oem hold-return") == 0) {
        if (hakios_ace6_hold_timed_return()) Reply("OKAY", "timer held");
        else Reply("FAIL", "timer already expired");
        return;
    }
    if (AsciiStrCmp(Cmd, "oem stop") == 0) {
        RuntimeStopReplyPending = !EFI_ERROR(Reply("OKAY", ""));
        return;
    }
    if (AsciiStrCmp(Cmd, "oem log-head") == 0 || AsciiStrCmp(Cmd, "oem log-tail") == 0 ||
        AsciiStrCmp(Cmd, "oem desktop-frames") == 0) {
        const BOOLEAN frames = AsciiStrCmp(Cmd, "oem desktop-frames") == 0;
        BlobValid = FALSE;
        BlobBytes = frames ? ace6_desktop_frame_snapshot(RuntimeLog, sizeof(RuntimeLog)) :
            loader_log_snapshot(RuntimeLog, sizeof(RuntimeLog), AsciiStrCmp(Cmd, "oem log-head") == 0);
        if (BlobBytes == 0) {
            Reply("FAIL", frames ? "no desktop frame available" : "console snapshot unavailable");
            return;
        }
        CopyMem(Blob, RuntimeLog, BlobBytes);
        WriteBackInvalidateDataCacheRange(Blob, BlobBytes);
        FinalCrc = ~ace6_usb_crc(0xffffffffU, RuntimeLog, BlobBytes, CrcTable);
        BlobValid = TRUE;
        Reply("OKAY", "");
        return;
    }
''' + marker)
    if direct_return:
        start = '        BlobBytes = frames ? ace6_desktop_frame_snapshot(RuntimeLog, sizeof(RuntimeLog)) :'
        replacement = '        if (DirectExitText) {\n            BlobBytes = DirectExitLength;\n            CopyMem(RuntimeLog, DirectExitText, BlobBytes);\n        } else BlobBytes = frames ? ace6_desktop_frame_snapshot(RuntimeLog, sizeof(RuntimeLog)) :'
        if start not in service:
            raise ValueError("USB snapshot length marker changed")
        service = service.replace(start, replacement, 1)
    return service


def add_direct_return(service, command):
    service = service.replace(command, 'static const char *DirectExitText;\nstatic uint32_t DirectExitLength;\nextern bool ace6_ufs_log_received(void);\n' + command, 1)
    marker = 'Cmd[Bytes]=0;UINT64 Requested;'
    if marker not in service:
        raise ValueError("USB service command packet format changed")
    return service.replace(marker, marker + '\n  if (DirectExitText && AsciiStrCmp(Cmd, "oem log-tail") && AsciiStrCmp(Cmd, "upload") &&\n      AsciiStrCmp(Cmd, "getvar:ram-crc32") && AsciiStrCmp(Cmd, "getvar:ram-bytes") &&\n      AsciiStrCmp(Cmd, "getvar:gpu-batch-stage")) {\n      Reply("FAIL", "exit log only");\n      return;\n  }\n  if (AsciiStrCmp(Cmd, "oem ufs-log-received") == 0) {\n      Reply(ace6_ufs_log_received() ? "OKAY" : "FAIL", "");\n      return;\n  }', 1)


def add_ipa_mailbox(service):
    marker = '  if(ace6_usb_download(Rx,Bytes,&Requested)&&Requested<=ACE6_XUSB_MAX_TRANSFER){'
    receive = '  VOID *Destination=Blob+Received;CopyMem(Destination,Rx,Bytes);RuntimeDataRxBytes+=Bytes;'
    getvar = '    else if(AsciiStrCmp(Name,"max-download-size")==0)Reply("OKAY","0x00010000");'
    for target in (marker, receive, getvar):
        if service.count(target) != 1:
            raise ValueError(f'USB service marker changed: {target}')
    service = service.replace(marker, '''
  if (ace6_usb_download(Rx, Bytes, &Requested) && Requested > CHUNK &&
      Requested <= ACE6_IPA_CHUNK_MAX && ipa_enabled) {
    if (!ace6_ipa_begin()) { Reply("FAIL", "IPA inbox busy or offline"); return; }
    BlobValid = FALSE;
    BlobBytes = 0;
    Total = Requested;
    Received = 0;
    Crc = 0xffffffffU;
    Phase = Download;
    AsciiSPrint(Text, sizeof(Text), "%08x", (UINT32)Requested);
    if (EFI_ERROR(Reply("DATA", Text)) || EFI_ERROR(Receive())) {
        Phase = Command;
        ace6_ipa_receive_aborted();
    }
    return;
  }
''' + marker)
    service = service.replace(receive, '''
  if (Total > CHUNK) {
    CopyMem(ipa_mailbox + Received, Rx, Bytes);
    Crc = ace6_usb_crc(Crc, ipa_mailbox + Received, Bytes, CrcTable);
    Received += Bytes;
    RuntimeDataRxBytes += Bytes;
    if (Received == Total) {
        Phase = Command;
        ace6_ipa_receive_done(Received, ~Crc);
        Reply("OKAY", "");
    } else if (EFI_ERROR(Receive())) {
        Phase = Command;
        ace6_ipa_receive_aborted();
        Reply("FAIL", "IPA receive failed");
    }
    return;
  }
''' + receive)
    service = service.replace('Phase=Command;BlobValid=FALSE;Reply("FAIL","invalid RAM data bounds");',
                              'Phase=Command;BlobValid=FALSE;ace6_ipa_receive_aborted();'
                              'Reply("FAIL","invalid RAM data bounds");')
    return service.replace(getvar, '''
    else if (AsciiStrCmp(Name, "max-download-size") == 0) {
        AsciiSPrint(Text, sizeof(Text), "0x%08x", ipa_enabled ? ACE6_IPA_CHUNK_MAX : CHUNK);
        Reply("OKAY", Text);
    } else if (AsciiStrCmp(Name, "ipa-result") == 0 && ipa_enabled) {
        Reply("OKAY", ace6_ipa_status(Text, sizeof(Text)));
    }
''')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--console-snapshot", action="store_true",
                        help="Enable console capture when linking RuntimeLog26.inc")
    parser.add_argument("--direct-return", action="store_true",
                        help="Use the Direct Metal return log service")
    args = parser.parse_args()
    if args.direct_return and not args.console_snapshot:
        parser.error("--direct-return requires --console-snapshot")
    usb = Path(__file__).resolve().parent
    firmware = usb.parent / "uefi/files/ace6UsbPkg/Include"
    for generator in ("GenerateDwc3.py", "GenerateService.py"):
        runpy.run_path(str(usb / generator), run_name="__main__")

    service = (usb / "GeneratedService.inc").read_text()
    for section in ("DECL", "ROUTE"):
        service, matches = re.subn(
            rf"/\* ACE6_DIAGNOSTICS_{section}_BEGIN \*/.*?"
            rf"/\* ACE6_DIAGNOSTICS_{section}_END \*/\n",
            "", service, flags=re.S,
        )
        if matches != 1:
            raise ValueError(f"USB service diagnostics {section} markers changed")

    marker = '    else if(AsciiStrCmp(Name,"version")==0)'
    if service.count(marker) != 1:
        raise ValueError("USB service getvar version marker changed")
    service = service.replace(marker, '''
    else if (AsciiStrCmp(Name, "gpu-batch-stage") == 0) {
        AsciiSPrint(Text, sizeof(Text), "%x", __atomic_load_n(&hakios_ace6_gpu_batch_stage, __ATOMIC_ACQUIRE));
        Reply("OKAY", Text);
    }
''' + marker)
    if args.console_snapshot:
        service = add_console_snapshot(service, args.direct_return)
        service = add_ipa_mailbox(service)

    inputs = [
        usb / "UefiShim.h", usb / "UsbDmaPool.h", usb / "UsbMapPlan.h",
        *(firmware / name for name in (
            "UsbGate.h", "UsbContext.h", "UsbWrapper.h",
            "UsbCoreReset.h", "UsbRamContract.h",
        )),
        usb / "GeneratedDwc3.inc",
    ]
    parts = [
        "/* Generated by devices/ace6/usb/GenerateRuntime26.py. */\n",
        "/* Use the final 4 MiB of the verified 64 MiB Ace 6 staging reservation. */\n",
        "#define ACE6_XUSB_DMA_BASE UINT64_C(0xc3c00000)\n",
    ]
    if args.console_snapshot:
        parts.append("extern size_t loader_log_snapshot(void *dest, size_t capacity, bool head);\n")
        parts.append("extern size_t ace6_desktop_frame_snapshot(void *dest, size_t capacity);\n")
        parts.append("extern bool hakios_ace6_hold_timed_return(void);\n")
        parts.append('#include "UsbIpaMailbox26.inc"\n')
    for path in inputs:
        source = re.sub(r'^#include "UsbGate\.h"\n', "", path.read_text(), flags=re.M)
        parts.append(f"\n/* {path.name} */\n{source}")
    parts.append(service)
    text = "".join(parts)
    if not args.output.exists() or args.output.read_text() != text:
        args.output.write_text(text)


if __name__ == "__main__":
    main()
