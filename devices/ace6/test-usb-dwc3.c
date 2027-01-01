// SPDX-License-Identifier: MIT
// Host integration check of the real frozen controller code, not a mock driver.
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <stdbool.h>
#include <string.h>
#include "../../xnu26/files/bsd/sys/ace6_battery.h"
#include "input/TouchDiagnostics.h"
#include "usb/UefiShim.h"
#include "uefi/files/ace6UsbPkg/Include/UsbWrapper.h"
#include "usb/UsbDmaPool.h"
#include "uefi/files/ace6UsbPkg/Include/UsbCoreReset.h"
#include "usb/GeneratedDwc3.inc"
#include "uefi/files/ace6UsbPkg/Include/UsbRamContract.h"
#include "usb/GeneratedService.inc"
static UINT64 xu_uptime_ms(void){return 1234;}
static void xu_log_line(const char *s){(void)s;}
static int touch_busy;
static int battery_unavailable;
static int thermal_unavailable;
static int adsp_unavailable;
static int xu_adsp_main_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes){(void)name;if(adsp_unavailable)return 0;return AsciiSPrint(out,bytes,"s=0 p=12 a=1 r=1 k=1 m=1 d=1 o=0")<bytes;}
static int xu_adsp_dtb_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes){(void)name;if(adsp_unavailable)return 0;return AsciiSPrint(out,bytes,"s=0 p=a i=1 m=1 w=1 a=1 d=1 o=0 z=1")<bytes;}
static int xu_adsp_metadata_getvar(CHAR8 *out,UINTN bytes){if(adsp_unavailable)return 0;return AsciiSPrint(out,bytes,"s=0 p=6 n=7 a=7 i=1 m=1 d=1 o=0 z=1")<bytes;}
static int xu_adsp_fw_getvar(CHAR8 *out,UINTN bytes){if(adsp_unavailable)return 0;return AsciiSPrint(out,bytes,"s=0 n=3a v=3a b=2680000")<bytes;}
static int xu_adsp_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes){
 (void)name;if(adsp_unavailable)return 0;return AsciiSPrint(out,bytes,"s=0 p=1000 m=1f n=5 r=600")<bytes;
}
static int xu_thermal_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes){
 if(thermal_unavailable)return 0;
 return AsciiSPrint(out,bytes,"%s",AsciiStrCmp(name,"thermal-top")==0?"cpu-0-0-0 63300mC":AsciiStrCmp(name,"thermal-state")==0?"n=1 g=2f b=f t=f744 h=1":"v=20010000 c=1 r=1 m=7fff t=f744")<bytes;
}
static int xu_battery_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes){
 if(battery_unavailable)return 0;
 return AsciiSPrint(out,bytes,"%s",AsciiStrCmp(name,"battery-source")==0?"s=1 p=32 m=64 n=1":AsciiStrCmp(name,"battery-state")==0?"s=0 n=1 e=0 r=2c g=1":AsciiStrCmp(name,"battery-gpio")==0?"a=84 b=84 x=1 y=1":"t=c10 v=1e14 i=64 f=0 p=32")<bytes;
}
static int xu_touch_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes){
 struct ace6_touch_diagnostics d;memset(&d,0xff,sizeof(d));
 unsigned selector=AsciiStrCmp(name,"touch-stats")==0?0:AsciiStrCmp(name,"touch-faults")==0?1:2;
 return !touch_busy&&ace6_touch_format(selector,&d,out,bytes);
}
static UINT8 host_reply[65536];static UINTN host_reply_bytes;
static EFI_STATUS EFIAPI host_transfer(EFI_USBFN_IO_PROTOCOL *u,UINT8 ep,EFI_USBFN_ENDPOINT_DIRECTION dir,UINTN *bytes,VOID *buf){
 (void)u;(void)ep;if(dir==EfiUsbEndpointDirectionDeviceTx){assert(*bytes<=sizeof(host_reply));CopyMem(host_reply,buf,*bytes);host_reply_bytes=*bytes;}return EFI_SUCCESS;
}
static void host_command(const char *s){TxPending=RxPending=FALSE;CopyMem(Rx,s,AsciiStrLen(s));CommandPacket(AsciiStrLen(s));}
static int host_prefix(const char *s){UINTN n=AsciiStrLen(s);return host_reply_bytes>=n&&AsciiStrnCmp((const char *)host_reply,s,n)==0;}
static UINT32 model[0x100000/4];static UINTN writes;
static bool strict_halt, active_bulk, bulk_end_seen, event_ack_seen;
static void model_halt(void)
{
    if (!(model[DWC3_DCTL / 4] & DWC3_DCTL_RUN_STOP) &&
        (!strict_halt || (!active_bulk && !model[DWC3_GEVNTCOUNT(0) / 4]))) {
        model[DWC3_DSTS / 4] |= DWC3_DSTS_DEVCTRLHLT;
    } else {
        model[DWC3_DSTS / 4] &= ~DWC3_DSTS_DEVCTRLHLT;
    }
}
static void xu_assert_fail(const char *m){fprintf(stderr,"DWC3 assertion: %s\n",m);abort();}
static void xu_fence(void){__sync_synchronize();}
static UINT32 xu_mmio_read(UINTN a){assert(a>=ACE6_USB_CORE&&a<ACE6_USB_CORE+0x100000&&!(a&3));return model[(a-ACE6_USB_CORE)/4];}
static void xu_mmio_write(UINTN a,UINT32 v){
 assert(a>=ACE6_USB_CORE&&a<ACE6_USB_CORE+0x100000&&!(a&3));writes++;unsigned o=(unsigned)(a-ACE6_USB_CORE);
 if (o == DWC3_DCTL) v &= ~DWC3_DCTL_CSFTRST;
 if (o >= 0xc80c && o < 0xc900 && (o & 15) == 12) {
    if (strict_halt && o == DWC3_DEP_BASE(2) + DWC3_DEPCMD &&
        DWC3_DEPCMD_CMD(v) == DWC3_DEPCMD_ENDTRANSFER) {
        assert(model[DWC3_DCTL / 4] & DWC3_DCTL_RUN_STOP);
        active_bulk = false;
        bulk_end_seen = true;
        model[DWC3_GEVNTCOUNT(0) / 4] += 4;
    }
    v = (v & ~DWC3_DEPCMD_CMDACT) | (1U << 16);
 }
 if (o == DWC3_GEVNTCOUNT(0)) {
    assert(v <= model[o / 4]);
    if (strict_halt && v != 0) event_ack_seen = true;
    model[o / 4] -= v;
 } else {
    model[o / 4] = v;
 }
 if (o == DWC3_DCTL || o == DWC3_GEVNTCOUNT(0)) model_halt();
}
static EFI_STATUS xu_stall(UINTN us){(void)us;return EFI_SUCCESS;}
EFI_STATUS UsbfnPlatformGetData(USBFN_PLATFORM_DATA *p){ZeroMem(p,sizeof(*p));p->ControllerBase=ACE6_USB_CORE;p->MaximumSpeed=UsbBusSpeedHigh;p->SuperSpeedPhyDisabled=TRUE;p->NumEndpoints=4;return EFI_SUCCESS;}
static UINT32 xu_platform_read(UINT64 a){return xu_mmio_read(a);}
static void xu_platform_write(UINT64 a,UINT32 v){xu_mmio_write(a,v);}
EFI_STATUS UsbfnPlatformPhyInit(void){return ace6_usb_wrapper_session(xu_platform_read,xu_platform_write,TRUE)?EFI_SUCCESS:EFI_DEVICE_ERROR;}
EFI_STATUS UsbfnPlatformPhyExit(void){return ace6_usb_wrapper_session(xu_platform_read,xu_platform_write,FALSE)?EFI_SUCCESS:EFI_DEVICE_ERROR;}
BOOLEAN UsbfnPlatformIsVbusPresent(void){return (xu_platform_read(ACE6_USB_QSCRATCH+0x10)&ACE6_USB_QSCRATCH_VBUS_VALID)!=0;}
VOID UsbfnPlatformDriverStatus(EFI_STATUS s){xu_driver_status=s;}
VOID UsbfnPlatformEvent(UINT32 event){(void)event;}
static BOOLEAN RuntimeStopReplyPending;
static unsigned aborted;
static void ace6_ipa_receive_aborted(void){aborted++;}
#define hakios_say(...) ((void)0)
static uint32_t xu_core_read(uint32_t reg){return xu_mmio_read(ACE6_USB_CORE + reg);}
static void xu_core_write(uint32_t reg, uint32_t v){xu_mmio_write(ACE6_USB_CORE + reg, v);}
static bool xu_controller_quiet(void){return (model[DWC3_DSTS/4]&DWC3_DSTS_DEVCTRLHLT)&&!(model[DWC3_DCTL/4]&DWC3_DCTL_RUN_STOP)&&!model[DWC3_DALEPENA/4]&&!model[DWC3_GEVNTADRLO(0)/4];}
static bool xu_dpdm_busy;
#include "../../xnu26/files/Ace6UsbSession.inc"
int main(void){unsigned cases=0;VOID *buffer=NULL;UINTN n;EFI_STATUS s;
#define CHECK(c) do{assert(c);cases++;}while(0)
 xu_dma_pool.virtual_base=aligned_alloc(4096,(size_t)ACE6_XUSB_DMA_BYTES);CHECK(xu_dma_pool.virtual_base!=NULL);
 model[DWC3_GSNPSID/4]=0x33313130;model[DWC3_DSTS/4]=DWC3_DSTS_DEVCTRLHLT;model[DWC3_GUSB2PHYCFG(0)/4]=0x00102400;
 s=InitUsbfnAce6XnuDwc3Driver(NULL,NULL);CHECK(!EFI_ERROR(s)&&xu_protocol&&xu_driver_status==EFI_SUCCESS);
 DWC3_DEV *d=&xu_static_device;
 CHECK(d->EventBufferPhys==ACE6_XUSB_DMA_BASE);
 CHECK((UINTN)d->EventBuffer!=(UINTN)d->EventBufferPhys);
 CHECK(xu_protocol->StartController(xu_protocol)==EFI_SUCCESS);
 CHECK(model[DWC3_GEVNTADRLO(0)/4]==(UINT32)d->EventBufferPhys&&model[DWC3_GEVNTADRHI(0)/4]==0);
 CHECK(xu_protocol->AllocateTransferBuffer(xu_protocol,65536,&buffer)==EFI_SUCCESS);
 CHECK(ace6_usb_dma_physical(&xu_dma_pool,buffer,65536)>=ACE6_XUSB_DMA_BASE);
 CHECK(Ace6XnuDwc3EnableEndpoint(d,3,UsbEndpointBulk,512,FALSE)==EFI_SUCCESS);
 n=512;CHECK(xu_protocol->Transfer(xu_protocol,1,EfiUsbEndpointDirectionDeviceTx,&n,buffer)==EFI_SUCCESS);
 CHECK(d->Endpoints[3].TrbPool->BufferPtrLow==(UINT32)ace6_usb_dma_physical(&xu_dma_pool,buffer,512));
 CHECK(d->Endpoints[3].TrbPool->BufferPtrHigh==0);
 CHECK(d->Endpoints[3].TransferStarted);
 Ace6XnuDwc3EndTransfer(d,3);n=512;UINT8 foreign[512];
 CHECK(xu_protocol->Transfer(xu_protocol,1,EfiUsbEndpointDirectionDeviceTx,&n,foreign)==EFI_INVALID_PARAMETER);
 CHECK(xu_protocol->StopController(xu_protocol)==EFI_SUCCESS);
 CHECK(model[DWC3_GUSB2PHYCFG(0)/4]&DWC3_GUSB2PHYCFG_SUSPHY);
 CHECK(xu_protocol->StartController(xu_protocol)==EFI_SUCCESS);
 CHECK(!(model[DWC3_GUSB2PHYCFG(0)/4]&(DWC3_GUSB2PHYCFG_SUSPHY|DWC3_GUSB2PHYCFG_ENBLSLPM)));
 CHECK(xu_protocol->StopController(xu_protocol)==EFI_SUCCESS);
 CHECK(xu_protocol->FreeTransferBuffer(xu_protocol,buffer)==EFI_SUCCESS);
 Usb=xu_protocol;CHECK(Usb->AllocateTransferBuffer(Usb,CHUNK,(VOID **)&Rx)==EFI_SUCCESS);
 CHECK(Usb->AllocateTransferBuffer(Usb,CHUNK,(VOID **)&Tx)==EFI_SUCCESS);
 CHECK(Usb->AllocateTransferBuffer(Usb,512,(VOID **)&Ctrl)==EFI_SUCCESS);
 CHECK(Usb->AllocateTransferBuffer(Usb,CHUNK,(VOID **)&Blob)==EFI_SUCCESS);
 /* Reproduce a missed detach event with an addressed, configured device.
  * Exercise the production worker's session transition with real DWC3 code. */
 const struct ace6_battery_usb absent = { .online = 0, .type = -1 };
 const struct ace6_battery_usb awaiting_type = { .online = 1, .type = -1 };
 const struct ace6_battery_usb unavailable = { .online = -1, .type = -1 };
 const struct ace6_battery_usb host = { .online = 1, .type = ACE6_USB_TYPE_SDP };
 const struct ace6_battery_usb charger = { .online = 1, .type = ACE6_USB_TYPE_BRICK_ID };
 CHECK(xu_session_sync(host));
 CHECK(xu_dpdm_busy);
 CHECK(UsbfnPlatformIsVbusPresent()&&d->Started&&d->Endpoints[0].TransferStarted);
 Configured=RxPending=TxPending=BlobValid=RuntimeStopReplyPending=TRUE;
 Phase=Download;Total=1024;Received=512;BlobBytes=512;
 model[DWC3_DCFG/4]|=DWC3_DCFG_DEVADDR(12);
 size_t live_before=xu_dma_pool.live;
 unsigned abort_before=aborted;
 UINTN writes_before=writes;
 CHECK(xu_session_sync(unavailable)&&Configured&&writes==writes_before);
 n = 64;
 CHECK(Usb->Transfer(Usb, 1, EfiUsbEndpointDirectionDeviceRx, &n, Rx) == EFI_SUCCESS);
 strict_halt = active_bulk = true;
 CHECK(xu_session_sync(absent)&&!d->Started&&!UsbfnPlatformIsVbusPresent()&&!xu_dpdm_busy);
 CHECK(!Configured&&!RxPending&&!TxPending&&!BlobValid&&!RuntimeStopReplyPending);
 CHECK(Phase==Command&&!Received&&!Total&&!BlobBytes&&aborted==abort_before+1);
 CHECK(xu_controller_quiet()&&xu_dma_pool.live==live_before);
 CHECK(bulk_end_seen&&event_ack_seen&&!model[DWC3_GEVNTCOUNT(0)/4]);
 strict_halt = false;
 writes_before=writes;
 CHECK(xu_session_sync(absent)&&xu_session_sync(unavailable)&&writes==writes_before);
 CHECK(xu_session_sync(awaiting_type)&&xu_session_sync(charger)&&writes==writes_before);
 const int32_t charge_only_types[] = {
   ACE6_USB_TYPE_DCP, ACE6_USB_TYPE_BRICK_ID, ACE6_USB_TYPE_HVDCP,
   ACE6_USB_TYPE_HVDCP_3, ACE6_USB_TYPE_HVDCP_3P5
 };
 for (unsigned i = 0; i < sizeof(charge_only_types) / sizeof(charge_only_types[0]); ++i) {
   struct ace6_battery_usb sample = { .online = 1, .type = charge_only_types[i] };
   CHECK(xu_session_sync(host)&&d->Started&&xu_dpdm_busy);
   /* A confirmed charger must park the gadget even if the detachment was missed. */
   CHECK(xu_session_sync(sample)&&!d->Started&&!xu_dpdm_busy&&xu_controller_quiet());
   CHECK(!UsbfnPlatformIsVbusPresent()&&
       (model[DWC3_GUSB2PHYCFG(0)/4]&DWC3_GUSB2PHYCFG_SUSPHY));
   writes_before = writes;
   CHECK(xu_session_sync(sample)&&xu_session_sync(awaiting_type)&&writes==writes_before);
 }
 const struct ace6_battery_usb cdp = { .online = 1, .type = ACE6_USB_TYPE_CDP };
 CHECK(xu_session_sync(cdp)&&d->Started&&UsbfnPlatformIsVbusPresent()&&xu_dpdm_busy);
 CHECK(!(model[DWC3_DCFG/4]&DWC3_DCFG_DEVADDR_MASK)&&d->Endpoints[0].TransferStarted);
 CHECK(xu_dma_pool.live==live_before&&!Configured);
 CHECK(xu_session_stop());
 /* A failed PHY suspend readback cannot release DP/DM to charging firmware. */
 xu_dpdm_busy = true;
 model[DWC3_GUSB2PHYCFG(0)/4] = UINT32_MAX;
 CHECK(!xu_session_park()&&xu_dpdm_busy);
 model[DWC3_GUSB2PHYCFG(0)/4] = 0;
 CHECK(xu_session_park()&&!xu_dpdm_busy);
 Usb->Transfer=host_transfer;Configured=TRUE;ace6_usb_crc_table(CrcTable);
 host_command("getvar:product");CHECK(host_prefix("OKAYace6-xnu-usb"));
 host_command("getvar:kernel-state");CHECK(host_prefix("OKAYrunning"));
 host_command("getvar:touch-stats");CHECK(host_prefix("OKAYf=ffffffff b=ffffffff")&&host_reply_bytes<=60&&Phase==Command);
 host_command("getvar:touch-faults");CHECK(host_prefix("OKAYr=ffffffff d=ffffffff")&&host_reply_bytes<=60);
 host_command("getvar:touch-wire");CHECK(host_prefix("OKAYh=ffffffff p=ffff t=ff v=ff")&&host_reply_bytes<=60);
 touch_busy=1;host_command("getvar:touch-stats");CHECK(host_prefix("FAILtouch busy")&&Phase==Command);
 host_command("getvar:touch-faults");CHECK(host_prefix("FAILtouch busy"));
 host_command("getvar:touch-wire");CHECK(host_prefix("FAILtouch busy"));touch_busy=0;
 host_command("getvar:battery-state");CHECK(host_prefix("OKAYs=0 n=1 e=0 r=2c g=1")&&host_reply_bytes<=60);
 host_command("getvar:battery-raw");CHECK(host_prefix("OKAYt=c10 v=1e14")&&host_reply_bytes<=60);
 host_command("getvar:battery-gpio");CHECK(host_prefix("OKAYa=84 b=84")&&host_reply_bytes<=60);
 host_command("getvar:battery-source");CHECK(host_prefix("OKAYs=1 p=32 m=64 n=1")&&host_reply_bytes<=60);
 battery_unavailable=1;host_command("getvar:battery-raw");CHECK(host_prefix("FAILbattery unavailable")&&Phase==Command);battery_unavailable=0;
 battery_unavailable=1;host_command("getvar:battery-source");CHECK(host_prefix("FAILbattery unavailable")&&Phase==Command);battery_unavailable=0;
 host_command("getvar:thermal-state");CHECK(host_prefix("OKAYn=1 g=2f b=f")&&host_reply_bytes<=60);
 host_command("getvar:thermal-top");CHECK(host_prefix("OKAYcpu-0-0-0 63300mC")&&host_reply_bytes<=60);
 for(unsigned b=0;b<4;b++){char name[32];snprintf(name,sizeof(name),"getvar:thermal-b%u",b);host_command(name);CHECK(host_prefix("OKAYv=20010000")&&host_reply_bytes<=60);}
 thermal_unavailable=1;host_command("getvar:thermal-state");CHECK(host_prefix("FAILthermal unavailable"));
 host_command("getvar:thermal-top");CHECK(host_prefix("FAILthermal unavailable"));thermal_unavailable=0;
 host_command("getvar:max-download-size");CHECK(host_prefix("OKAY0x00010000"));
 for(unsigned i=0;i<3;i++){
  const char *names[]={"getvar:adsp-state","getvar:adsp-queues","getvar:adsp-smp2p"};host_command(names[i]);CHECK(host_prefix("OKAYs=0")&&host_reply_bytes<=60);
  adsp_unavailable=1;host_command(names[i]);CHECK(host_prefix("FAILADSP observation unavailable")&&Phase==Command);adsp_unavailable=0;
 }
 host_command("getvar:adsp-fw");CHECK(host_prefix("OKAYs=0 n=3a v=3a")&&host_reply_bytes<=60);
 adsp_unavailable=1;host_command("getvar:adsp-fw");CHECK(host_prefix("FAILADSP firmware unavailable"));adsp_unavailable=0;
 host_command("getvar:adsp-meta");CHECK(host_prefix("OKAYs=0 p=6 n=7")&&host_reply_bytes<=60);
 adsp_unavailable=1;host_command("getvar:adsp-meta");CHECK(host_prefix("FAILADSP metadata unavailable"));adsp_unavailable=0;
 for(unsigned i=0;i<3;i++){const char *names[]={"getvar:adsp-dtb","getvar:adsp-power","getvar:adsp-qmp"};host_command(names[i]);CHECK(host_prefix("OKAYs=0 p=a")&&host_reply_bytes<=60);adsp_unavailable=1;host_command(names[i]);CHECK(host_prefix("FAILADSP DTB unavailable"));adsp_unavailable=0;}
 for(unsigned i=0;i<3;i++){const char *names[]={"getvar:adsp-main","getvar:adsp-ready","getvar:adsp-call"};host_command(names[i]);CHECK(host_prefix("OKAYs=0 p=12")&&host_reply_bytes<=60);adsp_unavailable=1;host_command(names[i]);CHECK(host_prefix("FAILADSP main unavailable"));adsp_unavailable=0;}
 host_command("download:00010001");CHECK(host_prefix("FAIL")&&Phase==Command);
 host_command("download:00000000");CHECK(host_prefix("FAIL")&&Phase==Command);
 host_command("flash:boot");CHECK(host_prefix("FAIL"));host_command("erase:userdata");CHECK(host_prefix("FAIL"));
 host_command("set_active:b");CHECK(host_prefix("FAIL"));host_command("boot");CHECK(host_prefix("FAIL"));
 host_command("download:00000009");CHECK(host_prefix("DATA00000009")&&Phase==Download);
 TxPending=RxPending=FALSE;CopyMem(Rx,"123456789",9);ReceivedPacket(9);CHECK(BlobValid&&BlobBytes==9&&FinalCrc==0xcbf43926U&&host_prefix("OKAY"));
 host_command("upload");CHECK(host_prefix("DATA00000009"));TxPending=FALSE;UploadNext();CHECK(host_reply_bytes==9&&AsciiStrnCmp((const char *)host_reply,"123456789",9)==0);
 TxPending=FALSE;UploadNext();CHECK(Phase==Command&&host_prefix("OKAY"));
 host_command("getvar:ram-crc32");CHECK(host_prefix("OKAYcbf43926"));
 host_command("getvar:xnu-rx-bytes");CHECK(host_prefix("OKAY9"));host_command("getvar:xnu-tx-bytes");CHECK(host_prefix("OKAY9"));
 host_command("download:00010000");CHECK(Total==65536&&Phase==Download);
 TxPending=RxPending=FALSE;for(unsigned i=0;i<65536;i++)Rx[i]=(UINT8)i;ReceivedPacket(65536);CHECK(BlobValid&&BlobBytes==65536);
 host_command("upload");TxPending=FALSE;UploadNext();CHECK(host_reply_bytes==65536);for(unsigned i=0;i<65536;i++)assert(host_reply[i]==(UINT8)i);cases++;
 TxPending=FALSE;UploadNext();CHECK(Phase==Command&&host_prefix("OKAY"));
 EFI_USB_DEVICE_REQUEST request={0x80,USB_REQ_GET_DESCRIPTOR,1<<8,0,18};TxPending=FALSE;Setup(&request);CHECK(host_reply_bytes==18&&host_reply[1]==1);
 request=(EFI_USB_DEVICE_REQUEST){0xc0,0x20,0,5,142};Setup(&request);CHECK(host_reply_bytes==142);
 CHECK(Usb->FreeTransferBuffer(Usb,Rx)==EFI_SUCCESS);CHECK(Usb->FreeTransferBuffer(Usb,Tx)==EFI_SUCCESS);
 CHECK(Usb->FreeTransferBuffer(Usb,Ctrl)==EFI_SUCCESS);CHECK(Usb->FreeTransferBuffer(Usb,Blob)==EFI_SUCCESS);
 Ace6XnuDwc3FreeResources(d);CHECK(xu_dma_pool.live==0);free(xu_dma_pool.virtual_base);
 printf("XNU DWC3 port: %u real-controller-code DMA translation/reset integration cases PASS; writes=%zu\n",cases,(size_t)writes);return 0;
}
