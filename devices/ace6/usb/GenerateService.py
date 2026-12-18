"""Reuse the tested control/fastboot framing with a strict 64KiB private buffer."""
from pathlib import Path
import hashlib,json,struct
p=Path(__file__).resolve().parent;source=p.parent/'uefi/files/ace6UsbPkg/UsbRam/UsbRam.c'
t=source.read_text();t=t[t.index('#define CHUNK'):t.index('STATIC VOID LinkState(')]
def swap(old,new):
 global t
 assert t.count(old)==1,old[:120]
 t=t.replace(old,new)
swap('#define CHUNK (256*1024)','#define CHUNK ACE6_XUSB_MAX_TRANSFER')
swap('STATIC UINT8 *Rx,*Tx,*Ctrl;','STATIC UINT8 *Rx,*Tx,*Ctrl,*Blob;\nSTATIC UINT64 RuntimeCommands,RuntimeDataRxBytes,RuntimeDataTxBytes;')
t=t.replace(',LastActivity,Frequency','').replace('LastActivity=GetPerformanceCounter();','')
t=t.replace('"ACE6RAM01"','"ACE6XNU01"').replace('"Ace6 RAM USB"','"Ace6 XNU USB debug"').replace('"ace6-ram-usb"','"ace6-xnu-usb"').replace('"0xc0000000"','"0x00010000"')
start=t.index('STATIC VOID Log(');end=t.index('STATIC EFI_STATUS Send(',start)
t=t[:start]+'''static UINT64 xu_uptime_ms(void);
static void xu_log_line(const char *text);
/* ACE6_DIAGNOSTICS_DECL_BEGIN */
static int xu_touch_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes);
static int xu_battery_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes);
static int xu_thermal_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes);
static int xu_adsp_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes);
static int xu_adsp_fw_getvar(CHAR8 *out,UINTN bytes);
static int xu_adsp_metadata_getvar(CHAR8 *out,UINTN bytes);
static int xu_adsp_dtb_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes);
static int xu_adsp_main_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes);
/* ACE6_CLOCK_QUERY_DECL_BEGIN */
#ifdef HAKIOS_ACE6_GPU_CLOCK
static int xu_gpu_clock_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes);
#endif
/* ACE6_CLOCK_QUERY_DECL_END */
/* ACE6_DIAGNOSTICS_DECL_END */
STATIC VOID Log(CONST CHAR8 *Format,...){CHAR8 buffer[256];va_list ap;va_start(ap,Format);vsnprintf(buffer,sizeof(buffer),Format,ap);va_end(ap);xu_log_line(buffer);}
'''+t[end:]
swap('if(ace6_usb_download(Rx,Bytes,&Requested)){','if(ace6_usb_download(Rx,Bytes,&Requested)&&Requested<=ACE6_XUSB_MAX_TRANSFER){')
swap('STATIC VOID CommandPacket(UINTN Bytes) {','STATIC VOID CommandPacket(UINTN Bytes) {\n  RuntimeCommands++;')
swap('if(AsciiStrCmp(Name,"version")==0)', '''if(AsciiStrCmp(Name,"kernel-state")==0)Reply("OKAY","running");
    else if(AsciiStrCmp(Name,"uptime-ms")==0){AsciiSPrint(Text,sizeof(Text),"%llx",(unsigned long long)xu_uptime_ms());Reply("OKAY",Text);}
    else if(AsciiStrCmp(Name,"xnu-rx-bytes")==0){AsciiSPrint(Text,sizeof(Text),"%llx",(unsigned long long)RuntimeDataRxBytes);Reply("OKAY",Text);}
    else if(AsciiStrCmp(Name,"xnu-tx-bytes")==0){AsciiSPrint(Text,sizeof(Text),"%llx",(unsigned long long)RuntimeDataTxBytes);Reply("OKAY",Text);}
/* ACE6_DIAGNOSTICS_ROUTE_BEGIN */
    else if(AsciiStrCmp(Name,"touch-stats")==0||AsciiStrCmp(Name,"touch-faults")==0||AsciiStrCmp(Name,"touch-wire")==0){if(xu_touch_getvar(Name,Text,sizeof(Text)))Reply("OKAY",Text);else Reply("FAIL","touch busy");}
    else if(AsciiStrCmp(Name,"battery-state")==0||AsciiStrCmp(Name,"battery-raw")==0||AsciiStrCmp(Name,"battery-gpio")==0||AsciiStrCmp(Name,"battery-source")==0){if(xu_battery_getvar(Name,Text,sizeof(Text)))Reply("OKAY",Text);else Reply("FAIL","battery unavailable");}
    else if(AsciiStrCmp(Name,"thermal-state")==0||AsciiStrCmp(Name,"thermal-top")==0||AsciiStrCmp(Name,"thermal-b0")==0||AsciiStrCmp(Name,"thermal-b1")==0||AsciiStrCmp(Name,"thermal-b2")==0||AsciiStrCmp(Name,"thermal-b3")==0){if(xu_thermal_getvar(Name,Text,sizeof(Text)))Reply("OKAY",Text);else Reply("FAIL","thermal unavailable");}
    else if(AsciiStrCmp(Name,"adsp-state")==0||AsciiStrCmp(Name,"adsp-queues")==0||AsciiStrCmp(Name,"adsp-smp2p")==0){if(xu_adsp_getvar(Name,Text,sizeof(Text)))Reply("OKAY",Text);else Reply("FAIL","ADSP observation unavailable");}
    else if(AsciiStrCmp(Name,"adsp-fw")==0){if(xu_adsp_fw_getvar(Text,sizeof(Text)))Reply("OKAY",Text);else Reply("FAIL","ADSP firmware unavailable");}
    else if(AsciiStrCmp(Name,"adsp-meta")==0){if(xu_adsp_metadata_getvar(Text,sizeof(Text)))Reply("OKAY",Text);else Reply("FAIL","ADSP metadata unavailable");}
    else if(AsciiStrCmp(Name,"adsp-dtb")==0||AsciiStrCmp(Name,"adsp-power")==0||AsciiStrCmp(Name,"adsp-qmp")==0){if(xu_adsp_dtb_getvar(Name,Text,sizeof(Text)))Reply("OKAY",Text);else Reply("FAIL","ADSP DTB unavailable");}
    else if(AsciiStrCmp(Name,"adsp-main")==0||AsciiStrCmp(Name,"adsp-ready")==0||AsciiStrCmp(Name,"adsp-call")==0){if(xu_adsp_main_getvar(Name,Text,sizeof(Text)))Reply("OKAY",Text);else Reply("FAIL","ADSP main unavailable");}
/* ACE6_CLOCK_QUERY_ROUTE_BEGIN */
#ifdef HAKIOS_ACE6_GPU_CLOCK
    else if(AsciiStrCmp(Name,"gpu-gcc-state")==0||AsciiStrCmp(Name,"gpu-gcc-vote")==0||AsciiStrCmp(Name,"gpu-gcc-stats")==0||AsciiStrCmp(Name,"gpu-gcc-lock")==0||AsciiStrCmp(Name,"gpu-gmu-state")==0||AsciiStrCmp(Name,"gpu-gmu-fw")==0||AsciiStrCmp(Name,"gpu-gmu-stop")==0||AsciiStrCmp(Name,"gpu-gmu-rsc")==0||AsciiStrCmp(Name,"gpu-gmu-io")==0||AsciiStrCmp(Name,"gpu-context")==0||AsciiStrCmp(Name,"gpu-context-io")==0||AsciiStrCmp(Name,"gpu-stream")==0||AsciiStrCmp(Name,"gpu-stage")==0||AsciiStrCmp(Name,"gpu-leases")==0||AsciiStrCmp(Name,"gpu-gmu-meta")==0||AsciiStrCmp(Name,"gpu-gmu-lease")==0||AsciiStrCmp(Name,"gpu-rscc-req")==0||AsciiStrCmp(Name,"gpu-rscc-after")==0||AsciiStrCmp(Name,"gpu-platform0")==0||AsciiStrCmp(Name,"gpu-platform1")==0||AsciiStrCmp(Name,"gpu-platform2")==0||AsciiStrCmp(Name,"gpu-platform3")==0||AsciiStrCmp(Name,"gpu-platform-meta")==0||AsciiStrCmp(Name,"gpu-hfi-state")==0||AsciiStrCmp(Name,"gpu-hfi-failure")==0||AsciiStrCmp(Name,"gpu-hfi-detail")==0||AsciiStrCmp(Name,"gpu-hfi-status0")==0||AsciiStrCmp(Name,"gpu-hfi-status1")==0||AsciiStrCmp(Name,"gpu-hfi-status2")==0||AsciiStrCmp(Name,"gpu-hfi-lease")==0||AsciiStrCmp(Name,"gpu-rscc-cycle")==0||AsciiStrCmp(Name,"gpu-rscc-wake")==0||AsciiStrCmp(Name,"gpu-rscc-sleep")==0||AsciiStrCmp(Name,"gpu-rscc-cycle-io")==0||AsciiStrCmp(Name,"gpu-hfi-vote")==0||AsciiStrCmp(Name,"gpu-hfi-vote-data")==0||AsciiStrCmp(Name,"gpu-gx-state")==0||AsciiStrCmp(Name,"gpu-gx-oob")==0||AsciiStrCmp(Name,"gpu-gx-power")==0||AsciiStrCmp(Name,"gpu-gx-lease")==0||AsciiStrCmp(Name,"gpu-gx-io")==0||AsciiStrCmp(Name,"gpu-gx-time")==0||AsciiStrCmp(Name,"gpu-zmap-state")==0||AsciiStrCmp(Name,"gpu-zmap-result")==0||AsciiStrCmp(Name,"gpu-zmap-va")==0||AsciiStrCmp(Name,"gpu-zmap-before-lo")==0||AsciiStrCmp(Name,"gpu-zmap-before-hi")==0||AsciiStrCmp(Name,"gpu-zmap-after-lo")==0||AsciiStrCmp(Name,"gpu-zmap-after-hi")==0||AsciiStrCmp(Name,"gpu-zmap-cpu")==0||AsciiStrCmp(Name,"gpu-zwin-state")==0||AsciiStrCmp(Name,"gpu-zwin-life")==0||AsciiStrCmp(Name,"gpu-zwin-va")==0||AsciiStrCmp(Name,"gpu-zwin-live-lo")==0||AsciiStrCmp(Name,"gpu-zwin-live-hi")==0||AsciiStrCmp(Name,"gpu-zwin-before-lo")==0||AsciiStrCmp(Name,"gpu-zwin-after-lo")==0||AsciiStrCmp(Name,"gpu-zap-state")==0||AsciiStrCmp(Name,"gpu-zap-gate")==0||AsciiStrCmp(Name,"gpu-zap-region")==0||AsciiStrCmp(Name,"gpu-zap-meta")==0||AsciiStrCmp(Name,"gpu-zap-stats")==0||AsciiStrCmp(Name,"gpu-zap-fids")==0||AsciiStrCmp(Name,"gpu-zap-status")==0||AsciiStrCmp(Name,"gpu-zap-x0-lo")==0||AsciiStrCmp(Name,"gpu-zap-x0-hi")==0||AsciiStrCmp(Name,"gpu-zap-x1-lo")==0||AsciiStrCmp(Name,"gpu-zap-x1-hi")==0||AsciiStrCmp(Name,"gpu-zap-calls")==0||AsciiStrCmp(Name,"gpu-cpmem-state")==0||AsciiStrCmp(Name,"gpu-cpmem-life")==0||AsciiStrCmp(Name,"gpu-cpmem-size")==0||AsciiStrCmp(Name,"gpu-cpmem-phys")==0||AsciiStrCmp(Name,"gpu-cpinit-state")==0||AsciiStrCmp(Name,"gpu-cpinit-seq")==0||AsciiStrCmp(Name,"gpu-cpinit-io")==0||AsciiStrCmp(Name,"gpu-cpinit-stop")==0||AsciiStrCmp(Name,"gpu-cpinit-error")==0||AsciiStrCmp(Name,"gpu-cpinit-value")==0||AsciiStrCmp(Name,"gpu-cpinit-map")==0||AsciiStrCmp(Name,"gpu-cpinit-oob")==0||AsciiStrCmp(Name,"gpu-cpsetup-state")==0||AsciiStrCmp(Name,"gpu-cpsetup-result")==0||AsciiStrCmp(Name,"gpu-cpexec-state")==0||AsciiStrCmp(Name,"gpu-cpexec-result")==0||AsciiStrCmp(Name,"gpu-cpexec-pointers")==0||AsciiStrCmp(Name,"gpu-cpexec-status")==0||AsciiStrCmp(Name,"gpu-cpexec-health")==0||AsciiStrCmp(Name,"gpu-cpexec-gmu")==0||AsciiStrCmp(Name,"gpu-cpexec-sticky")==0||AsciiStrCmp(Name,"gpu-cpexec-memory")==0||AsciiStrCmp(Name,"gpu-cpsecure-state")==0||AsciiStrCmp(Name,"gpu-cpsecure-result")==0||AsciiStrCmp(Name,"gpu-cpsecure-pointers")==0||AsciiStrCmp(Name,"gpu-cpsecure-status")==0||AsciiStrCmp(Name,"gpu-cpsecure-zap")==0||AsciiStrCmp(Name,"gpu-cpsecure-memory")==0||AsciiStrCmp(Name,"gpu-zap-resident")==0||AsciiStrCmp(Name,"gpu-cppost-state")==0||AsciiStrCmp(Name,"gpu-cppost-mmio")==0||AsciiStrCmp(Name,"gpu-cppost-image")==0||AsciiStrCmp(Name,"gpu-cppost-memory")==0||AsciiStrCmp(Name,"gpu-cppost-retire")==0||AsciiStrCmp(Name,"gpu-mw-state")==0||AsciiStrCmp(Name,"gpu-mw-result")==0||AsciiStrCmp(Name,"gpu-mw-pointers")==0||AsciiStrCmp(Name,"gpu-mw-health")==0||AsciiStrCmp(Name,"gpu-mw-native")==0||AsciiStrCmp(Name,"gpu-mw-memory")==0||AsciiStrCmp(Name,"gpu-mw-life")==0||AsciiStrCmp(Name,"gpu-mw-status")==0||AsciiStrCmp(Name,"gpu-coh-0")==0||AsciiStrCmp(Name,"gpu-coh-1")==0||AsciiStrCmp(Name,"gpu-coh-2")==0||AsciiStrCmp(Name,"gpu-coh-3")==0||AsciiStrCmp(Name,"gpu-coh-4")==0||AsciiStrCmp(Name,"gpu-coh-5")==0||AsciiStrCmp(Name,"gpu-coh-6")==0||AsciiStrCmp(Name,"gpu-coh-7")==0||AsciiStrCmp(Name,"gpu-coh-8")==0||AsciiStrCmp(Name,"gpu-coh-9")==0||AsciiStrCmp(Name,"gpu-coh-10")==0||AsciiStrCmp(Name,"gpu-coh-11")==0||AsciiStrCmp(Name,"gpu-coh-12")==0||AsciiStrCmp(Name,"gpu-coh-13")==0||AsciiStrCmp(Name,"gpu-coh-14")==0||AsciiStrCmp(Name,"gpu-coh-15")==0||AsciiStrCmp(Name,"gpu-coh-16")==0||AsciiStrCmp(Name,"gpu-coh-17")==0||AsciiStrCmp(Name,"gpu-coh-18")==0||AsciiStrCmp(Name,"gpu-coh-19")==0||AsciiStrCmp(Name,"gpu-coh-20")==0||AsciiStrCmp(Name,"gpu-coh-21")==0||AsciiStrCmp(Name,"gpu-coh-22")==0||AsciiStrCmp(Name,"gpu-coh-23")==0||AsciiStrCmp(Name,"gpu-coh-24")==0||AsciiStrCmp(Name,"gpu-coh-25")==0||AsciiStrCmp(Name,"gpu-coh-26")==0||AsciiStrCmp(Name,"gpu-coh-27")==0||AsciiStrCmp(Name,"gpu-coh-28")==0||AsciiStrCmp(Name,"gpu-coh-29")==0||AsciiStrCmp(Name,"gpu-coh-30")==0||AsciiStrCmp(Name,"gpu-coh-31")==0||AsciiStrCmp(Name,"gpu-coh-32")==0||AsciiStrCmp(Name,"gpu-coh-33")==0||AsciiStrCmp(Name,"gpu-coh-34")==0||AsciiStrCmp(Name,"gpu-coh-35")==0||AsciiStrCmp(Name,"gpu-coh-36")==0||AsciiStrCmp(Name,"gpu-coh-37")==0||AsciiStrCmp(Name,"gpu-coh-38")==0||AsciiStrCmp(Name,"gpu-coh-39")==0||AsciiStrCmp(Name,"gpu-coh-40")==0||AsciiStrCmp(Name,"gpu-coh-41")==0||AsciiStrCmp(Name,"gpu-coh-42")==0||AsciiStrCmp(Name,"gpu-coh-43")==0||AsciiStrCmp(Name,"gpu-coh-44")==0||AsciiStrCmp(Name,"gpu-coh-45")==0||AsciiStrCmp(Name,"gpu-coh-46")==0||AsciiStrCmp(Name,"gpu-coh-47")==0){if(xu_gpu_clock_getvar(Name,Text,sizeof(Text)))Reply("OKAY",Text);else Reply("FAIL","GPU clock busy");}
#endif
/* ACE6_CLOCK_QUERY_ROUTE_END */
/* ACE6_DIAGNOSTICS_ROUTE_END */
    else if(AsciiStrCmp(Name,"version")==0)''')
swap('(VOID *)(UINTN)(ACE6_USB_DATA_BASE+UploadAt)','Blob+UploadAt')
swap('if(!EFI_ERROR(S))UploadAt+=Bytes;','if(!EFI_ERROR(S)){UploadAt+=Bytes;RuntimeDataTxBytes+=Bytes;}')
swap('(VOID *)(UINTN)(ACE6_USB_DATA_BASE+Received)','Blob+Received')
swap('CopyMem(Destination,Rx,Bytes);','CopyMem(Destination,Rx,Bytes);RuntimeDataRxBytes+=Bytes;')
swap('CopyMem(Cmd,Rx,Bytes);','for(UINTN i=0;i<Bytes;i++)if(Rx[i]<32||Rx[i]>126){Reply("FAIL","invalid command encoding");return;}CopyMem(Cmd,Rx,Bytes);')
t=t.replace('; no XNU executed.','; XNU runtime buffer.')
t=t.replace('%Lx','%llx').replace('%r','%llx')
assert 'ACE6_USB_DATA_BASE' not in t and 'gBS' not in t and 'AllocatePages' not in t
name=('DeviceInterfaceGUID'+chr(0)).encode('utf-16le');value=('{F72FE0D4-CBCB-407D-8814-9ED673D0DD6B}'+chr(0)).encode('utf-16le')
size=14+len(name)+len(value);properties=struct.pack('<IHHH',10+size,0x100,5,1)+struct.pack('<IIH',size,1,len(name))+name+struct.pack('<I',len(value))+value
assert len(properties)==142
prefix='// SPDX-License-Identifier: MIT\n// Generated bounded XNU debug service; derived from the device-owned USB RAM service.\n'
prefix+='STATIC CONST UINT8 MsProperties[]={'+','.join(hex(x) for x in properties)+'};\n'
out=p/'GeneratedService.inc';out.write_text(prefix+t)
(p/'generated-service.json').write_text(json.dumps(dict(output='usb/GeneratedService.inc',sha256=hashlib.sha256(out.read_bytes()).hexdigest(),source_sha256=hashlib.sha256(source.read_bytes()).hexdigest(),maximum_download_bytes=65536,persistent_commands=False),indent=2)+'\n')
print('Generated 64KiB XNU-only fastboot data channel; no firmware service or unbounded RAM access')
