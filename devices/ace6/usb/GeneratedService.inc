// SPDX-License-Identifier: MIT
// Generated bounded XNU debug service; derived from the device-owned USB RAM service.
STATIC CONST UINT8 MsProperties[]={0x8e,0x0,0x0,0x0,0x0,0x1,0x5,0x0,0x1,0x0,0x84,0x0,0x0,0x0,0x1,0x0,0x0,0x0,0x28,0x0,0x44,0x0,0x65,0x0,0x76,0x0,0x69,0x0,0x63,0x0,0x65,0x0,0x49,0x0,0x6e,0x0,0x74,0x0,0x65,0x0,0x72,0x0,0x66,0x0,0x61,0x0,0x63,0x0,0x65,0x0,0x47,0x0,0x55,0x0,0x49,0x0,0x44,0x0,0x0,0x0,0x4e,0x0,0x0,0x0,0x7b,0x0,0x46,0x0,0x37,0x0,0x32,0x0,0x46,0x0,0x45,0x0,0x30,0x0,0x44,0x0,0x34,0x0,0x2d,0x0,0x43,0x0,0x42,0x0,0x43,0x0,0x42,0x0,0x2d,0x0,0x34,0x0,0x30,0x0,0x37,0x0,0x44,0x0,0x2d,0x0,0x38,0x0,0x38,0x0,0x31,0x0,0x34,0x0,0x2d,0x0,0x39,0x0,0x45,0x0,0x44,0x0,0x36,0x0,0x37,0x0,0x33,0x0,0x44,0x0,0x30,0x0,0x44,0x0,0x44,0x0,0x36,0x0,0x42,0x0,0x7d,0x0,0x0,0x0};
#define CHUNK ACE6_XUSB_MAX_TRANSFER
STATIC EFI_USBFN_IO_PROTOCOL *Usb;
STATIC UINT8 *Rx,*Tx,*Ctrl,*Blob;
STATIC UINT64 RuntimeCommands,RuntimeDataRxBytes,RuntimeDataTxBytes;
STATIC UINT8 DevDesc[]={18,1,0,2,0,0,0,64,0x70,0x2a,0x0d,0xd0,0,1,1,2,3,1};
STATIC UINT8 Config[]={9,2,32,0,1,1,0,0xc0,50,9,4,0,0,2,0xff,0x42,3,0,7,5,1,2,0,2,0,7,5,0x81,2,0,2,0};
STATIC UINT8 Qualifier[]={10,6,0,2,0,0,0,64,1,0};
STATIC UINT8 MsString[]={18,3,'M',0,'S',0,'F',0,'T',0,'1',0,'0',0,'0',0,0x20,0};
STATIC UINT8 MsCompat[]={40,0,0,0,0,1,4,0,1,0,0,0,0,0,0,0,0,1,'W','I','N','U','S','B',0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
STATIC_ASSERT(sizeof(DevDesc)==18,"device descriptor size");
STATIC_ASSERT(sizeof(Config)==32,"configuration descriptor size");
STATIC_ASSERT(sizeof(MsCompat)==40,"MS compatibility descriptor size");
STATIC EFI_USB_ENDPOINT_DESCRIPTOR *Eps[2]={(VOID *)(Config+18),(VOID *)(Config+25)};
STATIC EFI_USB_INTERFACE_INFO Interface={(VOID *)(Config+9),Eps};
STATIC EFI_USB_INTERFACE_INFO *Interfaces[]={&Interface};
STATIC EFI_USB_CONFIG_INFO Configuration={(VOID *)Config,Interfaces};
STATIC EFI_USB_CONFIG_INFO *Configurations[]={&Configuration};
STATIC EFI_USB_DEVICE_INFO Device={(VOID *)DevDesc,Configurations};
STATIC BOOLEAN Configured,RxPending,TxPending,BlobValid;
STATIC EFI_USB_BUS_SPEED Speed=UsbBusSpeedHigh;
STATIC UINT64 Total,Received,BlobBytes,UploadAt;
STATIC UINTN TxBytes;
STATIC UINT32 Crc,FinalCrc,CrcTable[256];
enum { Command,Download,Upload };
STATIC UINTN Phase;
static UINT64 xu_uptime_ms(void);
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
STATIC EFI_STATUS Send(CONST VOID *Data,UINTN Bytes) {
  if(TxPending||Bytes>CHUNK)return EFI_NOT_READY;
  CopyMem(Tx,Data,Bytes);TxBytes=Bytes;
  EFI_STATUS S=Usb->Transfer(Usb,1,EfiUsbEndpointDirectionDeviceTx,&Bytes,Tx);
  if(!EFI_ERROR(S))TxPending=TRUE;return S;
}
STATIC EFI_STATUS Reply(CONST CHAR8 *Prefix,CONST CHAR8 *Text) {
  CHAR8 Message[64];UINTN A=AsciiStrLen(Prefix),B=AsciiStrLen(Text);
  if(A!=4||B>60)return EFI_INVALID_PARAMETER;
  CopyMem(Message,Prefix,4);CopyMem(Message+4,Text,B);return Send(Message,4+B);
}
STATIC EFI_STATUS Receive(VOID) {
  if(!Configured||RxPending||Phase==Upload)return EFI_SUCCESS;
  UINTN Bytes=Phase==Download?(UINTN)MIN((UINT64)CHUNK,Total-Received):64;
  if(!Bytes)return EFI_INVALID_PARAMETER;
  EFI_STATUS S=Usb->Transfer(Usb,1,EfiUsbEndpointDirectionDeviceRx,&Bytes,Rx);
  if(!EFI_ERROR(S))RxPending=TRUE;return S;
}
STATIC EFI_STATUS StallEndpoint(UINT8 Endpoint,EFI_USBFN_ENDPOINT_DIRECTION Direction,BOOLEAN State) {
  return Usb->SetEndpointStallState(Usb,Endpoint,Direction,&State);
}
STATIC VOID Control(CONST VOID *Data,UINTN Bytes,UINTN Requested) {
  UINTN N=MIN(Bytes,Requested);if(!N)return;
  if(N>512){StallEndpoint(0,EfiUsbEndpointDirectionDeviceTx,TRUE);return;}
  CopyMem(Ctrl,Data,N);EFI_STATUS S=Usb->Transfer(Usb,0,EfiUsbEndpointDirectionDeviceTx,&N,Ctrl);
  if(EFI_ERROR(S))Log("USB control transfer=%llx\r\n",S);
}
STATIC VOID Setup(EFI_USB_DEVICE_REQUEST *R) {
  UINT8 Data[128]={0};UINTN N=0;BOOLEAN Known=FALSE;
  if(R->RequestType==0xc0&&R->Request==0x20&&R->Index==4){Control(MsCompat,sizeof(MsCompat),R->Length);return;}
  if((R->RequestType==0xc0||R->RequestType==0xc1)&&R->Request==0x20&&R->Index==5&&R->Value==0){Control(MsProperties,sizeof(MsProperties),R->Length);return;}
  if((R->RequestType&0x60)!=0)goto Stall;
  if(R->Request==USB_REQ_GET_DESCRIPTOR&&(R->RequestType&0x80)) {
    UINT8 Kind=(UINT8)(R->Value>>8),Index=(UINT8)R->Value;
    if(Kind==1){Control(DevDesc,sizeof(DevDesc),R->Length);return;}
    if(Kind==2||Kind==7){CopyMem(Data,Config,sizeof(Config));Data[1]=Kind;
      UINT16 Packet=Kind==7?(Speed==UsbBusSpeedFull?512:64):(Speed==UsbBusSpeedFull?64:512);
      Data[22]=(UINT8)Packet;Data[23]=(UINT8)(Packet>>8);Data[29]=(UINT8)Packet;Data[30]=(UINT8)(Packet>>8);Control(Data,sizeof(Config),R->Length);return;}
    if(Kind==6){Control(Qualifier,sizeof(Qualifier),R->Length);return;}
    if(Kind==3){
      if(Index==0){Data[0]=4;Data[1]=3;Data[2]=9;Data[3]=4;Control(Data,4,R->Length);return;}
      if(Index==0xee){Control(MsString,sizeof(MsString),R->Length);return;}
      CONST CHAR8 *String=Index==1?"HakiOS":Index==2?"Ace6 XNU USB debug":Index==3?"ACE6XNU01":NULL;
      if(!String)goto Stall;N=AsciiStrLen(String);if(N>60)goto Stall;Data[0]=(UINT8)(2+2*N);Data[1]=3;
      for(UINTN I=0;I<N;I++)Data[2+2*I]=(UINT8)String[I];Control(Data,2+2*N,R->Length);return;
    }
  }
  if(R->Request==USB_REQ_SET_CONFIG&&R->RequestType==0&&R->Length==0&&R->Value<=1){Configured=R->Value!=0;Known=TRUE;Log("USB configured=%u\r\n",Configured);if(Configured)Receive();}
  else if(R->Request==USB_REQ_GET_CONFIG&&(R->RequestType&0x80)){Data[0]=Configured;Control(Data,1,R->Length);return;}
  else if(R->Request==USB_REQ_GET_STATUS&&(R->RequestType&0x80)){Data[0]=(R->RequestType&0x1f)==0?1:0;Control(Data,2,R->Length);return;}
  else if(R->Request==USB_REQ_GET_INTERFACE&&(R->RequestType&0x80)){Control(Data,1,R->Length);return;}
  else if(R->Request==USB_REQ_SET_INTERFACE&&R->Value==0&&R->Length==0){Known=TRUE;if(Configured)Receive();}
  else if((R->Request==USB_REQ_CLEAR_FEATURE||R->Request==USB_REQ_SET_FEATURE)&&R->RequestType==2&&R->Value==0&&R->Length==0&&(R->Index&0x7f)<=1){
    StallEndpoint((UINT8)(R->Index&15),(R->Index&0x80)?EfiUsbEndpointDirectionDeviceTx:EfiUsbEndpointDirectionDeviceRx,R->Request==USB_REQ_SET_FEATURE);Known=TRUE;
  }
  if(Known)return;
Stall: StallEndpoint(0,EfiUsbEndpointDirectionDeviceTx,TRUE);
}
STATIC VOID UploadNext(VOID) {
  if(UploadAt==BlobBytes){Phase=Command;Reply("OKAY","");return;}
  UINTN Bytes=(UINTN)MIN((UINT64)CHUNK,BlobBytes-UploadAt);
  EFI_STATUS S=Send(Blob+UploadAt,Bytes);if(!EFI_ERROR(S)){UploadAt+=Bytes;RuntimeDataTxBytes+=Bytes;}
}
STATIC VOID CommandPacket(UINTN Bytes) {
  RuntimeCommands++;
  CHAR8 Cmd[65],Text[56];if(!Bytes||Bytes>64){Reply("FAIL","invalid command size");return;}
  for(UINTN i=0;i<Bytes;i++)if(Rx[i]<32||Rx[i]>126){Reply("FAIL","invalid command encoding");return;}CopyMem(Cmd,Rx,Bytes);Cmd[Bytes]=0;UINT64 Requested;
  if(ace6_usb_download(Rx,Bytes,&Requested)&&Requested<=ACE6_XUSB_MAX_TRANSFER){
    BlobValid=FALSE;BlobBytes=0;Total=Requested;Received=0;Crc=0xffffffffU;Phase=Download;
    AsciiSPrint(Text,sizeof(Text),"%08x",(UINT32)Requested);Reply("DATA",Text);Receive();return;
  }
  if(AsciiStrnCmp(Cmd,"getvar:",7)==0){CONST CHAR8 *Name=Cmd+7;
    if(AsciiStrCmp(Name,"kernel-state")==0)Reply("OKAY","running");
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
    else if(AsciiStrCmp(Name,"version")==0)Reply("OKAY","0.4");
    else if(AsciiStrCmp(Name,"product")==0)Reply("OKAY","ace6-xnu-usb");
    else if(AsciiStrCmp(Name,"serialno")==0)Reply("OKAY","ACE6XNU01");
    else if(AsciiStrCmp(Name,"max-download-size")==0)Reply("OKAY","0x00010000");
    else if(AsciiStrCmp(Name,"ram-crc32")==0&&BlobValid){AsciiSPrint(Text,sizeof(Text),"%08x",FinalCrc);Reply("OKAY",Text);}
    else if(AsciiStrCmp(Name,"ram-bytes")==0&&BlobValid){AsciiSPrint(Text,sizeof(Text),"%llx",BlobBytes);Reply("OKAY",Text);}
    else Reply("FAIL","unsupported or no complete image");
    return;
  }
  if(AsciiStrCmp(Cmd,"upload")==0&&BlobValid){Phase=Upload;UploadAt=0;AsciiSPrint(Text,sizeof(Text),"%08x",(UINT32)BlobBytes);Reply("DATA",Text);return;}
  Reply("FAIL","RAM transfer only; persistent commands denied");
}
STATIC VOID ReceivedPacket(UINTN Bytes) {
  if(Phase==Command){CommandPacket(Bytes);return;}
  if(Phase!=Download||!ace6_usb_chunk(Received,Bytes,Total)||Bytes>CHUNK){Phase=Command;BlobValid=FALSE;Reply("FAIL","invalid RAM data bounds");return;}
  VOID *Destination=Blob+Received;CopyMem(Destination,Rx,Bytes);RuntimeDataRxBytes+=Bytes;
  WriteBackInvalidateDataCacheRange(Destination,Bytes);Crc=ace6_usb_crc(Crc,Destination,Bytes,CrcTable);Received+=Bytes;
  if(Received==Total){BlobBytes=Total;FinalCrc=~Crc;BlobValid=TRUE;Phase=Command;
    Log("ACE6 USB RAM RECEIVED bytes=%llx crc32=%08x; XNU runtime buffer.\r\n",BlobBytes,FinalCrc);Reply("OKAY","");}
  else Receive();
}
