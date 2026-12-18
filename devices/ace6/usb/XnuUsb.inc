// SPDX-License-Identifier: MIT
// Serialized polled USB device debug channel. All DMA stays in the explicitly
// sealed launch profile's low-memory workspace; no firmware services are called.
struct xu_map {uint64_t physical,size;vm_offset_t virtual_address;};
static struct xu_map xu_maps[]={ACE6_XUSB_MMIO_MAPS};
static LCK_GRP_DECLARE(xu_group,"ace6-xnu-usb");
static LCK_MTX_DECLARE(xu_lock,&xu_group);
static uint32_t xu_stop_requested,xu_cleanup_io;
static unsigned xu_ready,xu_polls,xu_events,xu_errors,xu_allow_write,xu_touched,xu_cleanup_done,xu_quiet,xu_started_once;
static struct ace6_usb_gate xu_gate;
static struct ace6_usb_context xu_context;
static struct ace6_usb_wrapper xu_wrapper;
SYSCTL_DECL(_kern_hakios);
SYSCTL_UINT(_kern_hakios,OID_AUTO,ace6_usb_ready,CTLFLAG_RD|CTLFLAG_LOCKED,&xu_ready,0,"Ace6 XNU USB debug device active");
SYSCTL_UINT(_kern_hakios,OID_AUTO,ace6_usb_polls,CTLFLAG_RD|CTLFLAG_LOCKED,&xu_polls,0,"Ace6 USB event poll iterations");
static int xu_io_allowed(void){return !__atomic_load_n(&xu_stop_requested,__ATOMIC_ACQUIRE)||__atomic_load_n(&xu_cleanup_io,__ATOMIC_ACQUIRE);}
static void xu_fence(void){__asm__ volatile("dmb osh"::: "memory");}
static vm_offset_t xu_address(uint64_t a){
 for(unsigned i=0;i<sizeof(xu_maps)/sizeof(xu_maps[0]);i++)if(a>=xu_maps[i].physical&&a-xu_maps[i].physical<=xu_maps[i].size-4)return xu_maps[i].virtual_address+(vm_offset_t)(a-xu_maps[i].physical);
 return 0;
}
static UINT32 xu_mmio_read(UINTN a){
 if(!xu_io_allowed()||(a&3))return UINT32_MAX;vm_offset_t v=xu_address(a);if(!v)return UINT32_MAX;
 xu_fence();UINT32 r=*(volatile UINT32 *)v;xu_fence();return r;
}
static void xu_mmio_write(UINTN a,UINT32 value){
 if(!xu_io_allowed()||!xu_allow_write||(a&3))return;
 if(!((a>=ACE6_USB_CORE+0xc100&&a<ACE6_USB_CORE+0xc900)||a==ACE6_USB_QSCRATCH+8||a==ACE6_USB_QSCRATCH+0x10)){xu_errors++;return;}
 vm_offset_t v=xu_address(a);if(!v){xu_errors++;return;}xu_touched=1;
 xu_fence();*(volatile UINT32 *)v=value;xu_fence();
}
static EFI_STATUS xu_stall(UINTN us){if(us>500000)return EFI_INVALID_PARAMETER;delay_for_interval((uint32_t)us,NSEC_PER_USEC);return EFI_SUCCESS;}
static void xu_assert_fail(const char *message){panic("ace6 USB controller invariant: %s",message);}
static UINT64 xu_uptime_ms(void){uint64_t ns;absolutetime_to_nanoseconds(mach_absolute_time(),&ns);return ns/NSEC_PER_MSEC;}
static void xu_log_line(const char *text){hakios_tl("ace6-usb: %s",text);}
extern int hakios_ace6_s3910_diagnostics(unsigned,char *,unsigned);
static int xu_touch_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes){
 if(bytes>56)return 0;
 unsigned selector=AsciiStrCmp(name,"touch-stats")==0?0:AsciiStrCmp(name,"touch-faults")==0?1:2;
 return hakios_ace6_s3910_diagnostics(selector,out,(unsigned)bytes);
}
/* ACE6_CLOCK_QUERY_IMPL_BEGIN */
#ifdef HAKIOS_ACE6_GPU_CLOCK
extern int hakios_ace6_gpu_clock_diagnostics(unsigned,char *,unsigned);
static int xu_gpu_clock_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes)
{
 if(bytes>56)return 0;
 unsigned page=AsciiStrCmp(name,"gpu-gcc-state")==0?0:AsciiStrCmp(name,"gpu-gcc-vote")==0?1:AsciiStrCmp(name,"gpu-gcc-stats")==0?2:3;
 if(AsciiStrCmp(name,"gpu-gmu-state")==0)page=4;
 if(AsciiStrCmp(name,"gpu-gmu-fw")==0)page=5;
 if(AsciiStrCmp(name,"gpu-gmu-stop")==0)page=6;
 if(AsciiStrCmp(name,"gpu-gmu-rsc")==0)page=7;
 if(AsciiStrCmp(name,"gpu-gmu-io")==0)page=8;
 if(AsciiStrCmp(name,"gpu-context")==0)page=9;
 if(AsciiStrCmp(name,"gpu-context-io")==0)page=10;
 if(AsciiStrCmp(name,"gpu-stream")==0)page=11;
 if(AsciiStrCmp(name,"gpu-stage")==0)page=12;
 if(AsciiStrCmp(name,"gpu-leases")==0)page=13;
 if(AsciiStrCmp(name,"gpu-gmu-meta")==0)page=14;
 if(AsciiStrCmp(name,"gpu-gmu-lease")==0)page=15;
 if(AsciiStrCmp(name,"gpu-rscc-req")==0)page=16;
 if(AsciiStrCmp(name,"gpu-rscc-after")==0)page=17;
 if(AsciiStrCmp(name,"gpu-platform0")==0)page=18;
 if(AsciiStrCmp(name,"gpu-platform1")==0)page=19;
 if(AsciiStrCmp(name,"gpu-platform2")==0)page=20;
 if(AsciiStrCmp(name,"gpu-platform3")==0)page=21;
 if(AsciiStrCmp(name,"gpu-platform-meta")==0)page=22;
 if(AsciiStrCmp(name,"gpu-hfi-state")==0)page=23;
 if(AsciiStrCmp(name,"gpu-hfi-failure")==0)page=24;
 if(AsciiStrCmp(name,"gpu-hfi-detail")==0)page=25;
 if(AsciiStrCmp(name,"gpu-hfi-status0")==0)page=26;
 if(AsciiStrCmp(name,"gpu-hfi-status1")==0)page=27;
 if(AsciiStrCmp(name,"gpu-hfi-status2")==0)page=28;
 if(AsciiStrCmp(name,"gpu-hfi-lease")==0)page=29;
 if(AsciiStrCmp(name,"gpu-rscc-cycle")==0)page=30;
 if(AsciiStrCmp(name,"gpu-rscc-wake")==0)page=31;
 if(AsciiStrCmp(name,"gpu-rscc-sleep")==0)page=32;
 if(AsciiStrCmp(name,"gpu-rscc-cycle-io")==0)page=33;
 if(AsciiStrCmp(name,"gpu-hfi-vote")==0)page=34;
 if(AsciiStrCmp(name,"gpu-hfi-vote-data")==0)page=35;
 if(AsciiStrCmp(name,"gpu-gx-state")==0)page=36;
 if(AsciiStrCmp(name,"gpu-gx-oob")==0)page=37;
 if(AsciiStrCmp(name,"gpu-gx-power")==0)page=38;
 if(AsciiStrCmp(name,"gpu-gx-lease")==0)page=39;
 if(AsciiStrCmp(name,"gpu-gx-io")==0)page=40;
 if(AsciiStrCmp(name,"gpu-gx-time")==0)page=41;
 if(AsciiStrCmp(name,"gpu-zmap-state")==0)page=42;
 if(AsciiStrCmp(name,"gpu-zmap-result")==0)page=43;
 if(AsciiStrCmp(name,"gpu-zmap-va")==0)page=44;
 if(AsciiStrCmp(name,"gpu-zmap-before-lo")==0)page=45;
 if(AsciiStrCmp(name,"gpu-zmap-before-hi")==0)page=46;
 if(AsciiStrCmp(name,"gpu-zmap-after-lo")==0)page=47;
 if(AsciiStrCmp(name,"gpu-zmap-after-hi")==0)page=48;
 if(AsciiStrCmp(name,"gpu-zmap-cpu")==0)page=49;
 if(AsciiStrCmp(name,"gpu-zwin-state")==0)page=50;
 if(AsciiStrCmp(name,"gpu-zwin-life")==0)page=51;
 if(AsciiStrCmp(name,"gpu-zwin-va")==0)page=52;
 if(AsciiStrCmp(name,"gpu-zwin-live-lo")==0)page=53;
 if(AsciiStrCmp(name,"gpu-zwin-live-hi")==0)page=54;
 if(AsciiStrCmp(name,"gpu-zwin-before-lo")==0)page=55;
 if(AsciiStrCmp(name,"gpu-zwin-after-lo")==0)page=56;
 if(AsciiStrCmp(name,"gpu-zap-state")==0)page=57;
 if(AsciiStrCmp(name,"gpu-zap-gate")==0)page=58;
 if(AsciiStrCmp(name,"gpu-zap-region")==0)page=59;
 if(AsciiStrCmp(name,"gpu-zap-meta")==0)page=60;
 if(AsciiStrCmp(name,"gpu-zap-stats")==0)page=61;
 if(AsciiStrCmp(name,"gpu-zap-fids")==0)page=62;
 if(AsciiStrCmp(name,"gpu-zap-status")==0)page=63;
 if(AsciiStrCmp(name,"gpu-zap-x0-lo")==0)page=64;
 if(AsciiStrCmp(name,"gpu-zap-x0-hi")==0)page=65;
 if(AsciiStrCmp(name,"gpu-zap-x1-lo")==0)page=66;
 if(AsciiStrCmp(name,"gpu-zap-x1-hi")==0)page=67;
 if(AsciiStrCmp(name,"gpu-zap-calls")==0)page=68;
 if(AsciiStrCmp(name,"gpu-cpmem-state")==0)page=69;
 if(AsciiStrCmp(name,"gpu-cpmem-life")==0)page=70;
 if(AsciiStrCmp(name,"gpu-cpmem-size")==0)page=71;
 if(AsciiStrCmp(name,"gpu-cpmem-phys")==0)page=72;
 if(AsciiStrCmp(name,"gpu-cpinit-state")==0)page=73;
 if(AsciiStrCmp(name,"gpu-cpinit-seq")==0)page=74;
 if(AsciiStrCmp(name,"gpu-cpinit-io")==0)page=75;
 if(AsciiStrCmp(name,"gpu-cpinit-stop")==0)page=76;
 if(AsciiStrCmp(name,"gpu-cpinit-error")==0)page=77;
 if(AsciiStrCmp(name,"gpu-cpinit-value")==0)page=78;
 if(AsciiStrCmp(name,"gpu-cpinit-map")==0)page=79;
 if(AsciiStrCmp(name,"gpu-cpinit-oob")==0)page=80;
 if(AsciiStrCmp(name,"gpu-cpsetup-state")==0)page=81;
 if(AsciiStrCmp(name,"gpu-cpsetup-result")==0)page=82;
 if(AsciiStrCmp(name,"gpu-cpexec-state")==0)page=83;
 if(AsciiStrCmp(name,"gpu-cpexec-result")==0)page=84;
 if(AsciiStrCmp(name,"gpu-cpexec-pointers")==0)page=85;
 if(AsciiStrCmp(name,"gpu-cpexec-status")==0)page=86;
 if(AsciiStrCmp(name,"gpu-cpexec-health")==0)page=87;
 if(AsciiStrCmp(name,"gpu-cpexec-gmu")==0)page=88;
 if(AsciiStrCmp(name,"gpu-cpexec-sticky")==0)page=89;
 if(AsciiStrCmp(name,"gpu-cpexec-memory")==0)page=90;
 if(AsciiStrCmp(name,"gpu-cpsecure-state")==0)page=91;
 if(AsciiStrCmp(name,"gpu-cpsecure-result")==0)page=92;
 if(AsciiStrCmp(name,"gpu-cpsecure-pointers")==0)page=93;
 if(AsciiStrCmp(name,"gpu-cpsecure-status")==0)page=94;
 if(AsciiStrCmp(name,"gpu-cpsecure-zap")==0)page=95;
 if(AsciiStrCmp(name,"gpu-cpsecure-memory")==0)page=96;
 if(AsciiStrCmp(name,"gpu-zap-resident")==0)page=97;
 if(AsciiStrCmp(name,"gpu-cppost-state")==0)page=98;
 if(AsciiStrCmp(name,"gpu-cppost-mmio")==0)page=99;
 if(AsciiStrCmp(name,"gpu-cppost-image")==0)page=100;
 if(AsciiStrCmp(name,"gpu-cppost-memory")==0)page=101;
 if(AsciiStrCmp(name,"gpu-cppost-retire")==0)page=102;
 if(AsciiStrCmp(name,"gpu-mw-state")==0)page=103;
 if(AsciiStrCmp(name,"gpu-mw-result")==0)page=104;
 if(AsciiStrCmp(name,"gpu-mw-pointers")==0)page=105;
 if(AsciiStrCmp(name,"gpu-mw-health")==0)page=106;
 if(AsciiStrCmp(name,"gpu-mw-native")==0)page=107;
 if(AsciiStrCmp(name,"gpu-mw-memory")==0)page=108;
 if(AsciiStrCmp(name,"gpu-mw-life")==0)page=109;
 if(AsciiStrCmp(name,"gpu-mw-status")==0)page=110;
 if(AsciiStrCmp(name,"gpu-coh-0")==0)page=111;
 if(AsciiStrCmp(name,"gpu-coh-1")==0)page=112;
 if(AsciiStrCmp(name,"gpu-coh-2")==0)page=113;
 if(AsciiStrCmp(name,"gpu-coh-3")==0)page=114;
 if(AsciiStrCmp(name,"gpu-coh-4")==0)page=115;
 if(AsciiStrCmp(name,"gpu-coh-5")==0)page=116;
 if(AsciiStrCmp(name,"gpu-coh-6")==0)page=117;
 if(AsciiStrCmp(name,"gpu-coh-7")==0)page=118;
 if(AsciiStrCmp(name,"gpu-coh-8")==0)page=119;
 if(AsciiStrCmp(name,"gpu-coh-9")==0)page=120;
 if(AsciiStrCmp(name,"gpu-coh-10")==0)page=121;
 if(AsciiStrCmp(name,"gpu-coh-11")==0)page=122;
 if(AsciiStrCmp(name,"gpu-coh-12")==0)page=123;
 if(AsciiStrCmp(name,"gpu-coh-13")==0)page=124;
 if(AsciiStrCmp(name,"gpu-coh-14")==0)page=125;
 if(AsciiStrCmp(name,"gpu-coh-15")==0)page=126;
 if(AsciiStrCmp(name,"gpu-coh-16")==0)page=127;
 if(AsciiStrCmp(name,"gpu-coh-17")==0)page=128;
 if(AsciiStrCmp(name,"gpu-coh-18")==0)page=129;
 if(AsciiStrCmp(name,"gpu-coh-19")==0)page=130;
 if(AsciiStrCmp(name,"gpu-coh-20")==0)page=131;
 if(AsciiStrCmp(name,"gpu-coh-21")==0)page=132;
 if(AsciiStrCmp(name,"gpu-coh-22")==0)page=133;
 if(AsciiStrCmp(name,"gpu-coh-23")==0)page=134;
 if(AsciiStrCmp(name,"gpu-coh-24")==0)page=135;
 if(AsciiStrCmp(name,"gpu-coh-25")==0)page=136;
 if(AsciiStrCmp(name,"gpu-coh-26")==0)page=137;
 if(AsciiStrCmp(name,"gpu-coh-27")==0)page=138;
 if(AsciiStrCmp(name,"gpu-coh-28")==0)page=139;
 if(AsciiStrCmp(name,"gpu-coh-29")==0)page=140;
 if(AsciiStrCmp(name,"gpu-coh-30")==0)page=141;
 if(AsciiStrCmp(name,"gpu-coh-31")==0)page=142;
 if(AsciiStrCmp(name,"gpu-coh-32")==0)page=143;
 if(AsciiStrCmp(name,"gpu-coh-33")==0)page=144;
 if(AsciiStrCmp(name,"gpu-coh-34")==0)page=145;
 if(AsciiStrCmp(name,"gpu-coh-35")==0)page=146;
 if(AsciiStrCmp(name,"gpu-coh-36")==0)page=147;
 if(AsciiStrCmp(name,"gpu-coh-37")==0)page=148;
 if(AsciiStrCmp(name,"gpu-coh-38")==0)page=149;
 if(AsciiStrCmp(name,"gpu-coh-39")==0)page=150;
 if(AsciiStrCmp(name,"gpu-coh-40")==0)page=151;
 if(AsciiStrCmp(name,"gpu-coh-41")==0)page=152;
 if(AsciiStrCmp(name,"gpu-coh-42")==0)page=153;
 if(AsciiStrCmp(name,"gpu-coh-43")==0)page=154;
 if(AsciiStrCmp(name,"gpu-coh-44")==0)page=155;
 if(AsciiStrCmp(name,"gpu-coh-45")==0)page=156;
 if(AsciiStrCmp(name,"gpu-coh-46")==0)page=157;
 if(AsciiStrCmp(name,"gpu-coh-47")==0)page=158;
 return hakios_ace6_gpu_clock_diagnostics(page,out,(unsigned)bytes);
}
#endif
/* ACE6_CLOCK_QUERY_IMPL_END */
// ACE6_GAUGE_IMPLEMENTATION
// ACE6_THERMAL_IMPLEMENTATION
// ACE6_ADSP_OBSERVE_IMPLEMENTATION
// ACE6_ADSP_FIRMWARE_IMPLEMENTATION
// ACE6_ADSP_METADATA_IMPLEMENTATION
// ACE6_ADSP_DTB_IMPLEMENTATION
// ACE6_ADSP_MAIN_IMPLEMENTATION
static UINT32 xu_gate_read(UINT64 a){return xu_mmio_read((UINTN)a);}
static void xu_gate_write(UINT64 a,UINT32 v){xu_mmio_write((UINTN)a,v);}
static void xu_gate_delay(UINT32 us){(void)xu_stall(us);}
static EFI_STATUS xu_platform_check(void){
 ZeroMem(&xu_gate,sizeof(xu_gate));ZeroMem(&xu_context,sizeof(xu_context));
 UINT32 gate=ace6_usb_check(xu_gate_read,&xu_gate);
 if(gate==UsbGateSmmuTranslated&&xu_gate.matches==1&&((xu_gate.s2cr>>16)&3)==0&&ace6_usb_context_check(xu_gate_read,&xu_gate,&xu_context)==UsbContextIdentity){xu_gate.code=UsbGateReady;xu_gate.phase=7;gate=UsbGateReady;}
 return gate==UsbGateReady?EFI_SUCCESS:EFI_NOT_READY;
}
EFI_STATUS UsbfnPlatformGetData(USBFN_PLATFORM_DATA *data){
 EFI_STATUS s=xu_platform_check();if(EFI_ERROR(s))return s;ZeroMem(data,sizeof(*data));
 data->ControllerBase=ACE6_USB_CORE;data->MaximumSpeed=UsbBusSpeedHigh;
 data->UtmiWidth=(xu_gate.usb2_cfg&8)?UsbfnUtmiWidth16Bit:UsbfnUtmiWidth8Bit;
 data->Usb2FreeClockExists=(xu_gate.usb2_cfg&(1U<<30))!=0;data->SuperSpeedPhyDisabled=TRUE;data->VendorId=0x2a70;data->ProductId=0xd00d;xu_allow_write=1;return EFI_SUCCESS;
}
EFI_STATUS UsbfnPlatformPhyInit(void){
 EFI_STATUS s=xu_platform_check();if(EFI_ERROR(s))return s;
 return ace6_usb_wrapper_prepare(xu_gate_read,xu_gate_write,xu_gate_delay,&xu_wrapper)==UsbWrapperReady?EFI_SUCCESS:EFI_DEVICE_ERROR;
}
EFI_STATUS UsbfnPlatformPhyExit(void){return EFI_SUCCESS;}
BOOLEAN UsbfnPlatformIsVbusPresent(void){return TRUE;}
VOID UsbfnPlatformDriverStatus(EFI_STATUS status){xu_driver_status=status;}
VOID UsbfnPlatformEvent(UINT32 event){(void)event;}
static unsigned xu_force_halt(void){
 if(!xu_touched)return 1;
 UINT32 ctl=xu_mmio_read(ACE6_USB_CORE+0xc704);if(ctl==UINT32_MAX)return 0;
 xu_mmio_write(ACE6_USB_CORE+0xc704,ctl&~(1U<<31));
 unsigned n;for(n=0;n<10000;n++){UINT32 s=xu_mmio_read(ACE6_USB_CORE+0xc70c);if(s==UINT32_MAX)return 0;if(s&(1U<<22))break;xu_stall(1);}
 if(n==10000)return 0;
 xu_mmio_write(ACE6_USB_CORE+0xc708,0);xu_mmio_write(ACE6_USB_CORE+0xc720,0);
 xu_mmio_write(ACE6_USB_CORE+0xc408,0x80000000U);
 xu_mmio_write(ACE6_USB_CORE+0xc400,0);xu_mmio_write(ACE6_USB_CORE+0xc404,0);
 UINT32 count=xu_mmio_read(ACE6_USB_CORE+0xc40c)&0xffffU;if(count)xu_mmio_write(ACE6_USB_CORE+0xc40c,count);
 xu_fence();return (xu_mmio_read(ACE6_USB_CORE+0xc704)&(1U<<31))==0&&
  (xu_mmio_read(ACE6_USB_CORE+0xc70c)&(1U<<22))&&xu_mmio_read(ACE6_USB_CORE+0xc708)==0&&xu_mmio_read(ACE6_USB_CORE+0xc720)==0&&
  xu_mmio_read(ACE6_USB_CORE+0xc400)==0&&xu_mmio_read(ACE6_USB_CORE+0xc404)==0;
}
static void xu_stop_locked(void){
 if(xu_cleanup_done)return;
 __atomic_store_n(&xu_cleanup_io,1,__ATOMIC_RELEASE);xu_ready=0;xg_restore();
 if(Usb&&xu_static_device.Started)(void)Usb->StopController(Usb);
 xu_quiet=xu_force_halt();
 if(xu_quiet&&Usb){
  if(Rx)(void)Usb->FreeTransferBuffer(Usb,Rx);if(Tx)(void)Usb->FreeTransferBuffer(Usb,Tx);
  if(Ctrl)(void)Usb->FreeTransferBuffer(Usb,Ctrl);if(Blob)(void)Usb->FreeTransferBuffer(Usb,Blob);
  Rx=Tx=Ctrl=Blob=NULL;Ace6XnuDwc3FreeResources(&xu_static_device);
 }
 xu_cleanup_done=1;__atomic_store_n(&xu_cleanup_io,0,__ATOMIC_RELEASE);
}
void hakios_ace6_usb_stop(void){
 // Drain the current bounded gauge/thermal/USB poll before denying worker IO.
 lck_mtx_lock(&xu_lock);if(!hakios_ace6_adsp_can_return()){hakios_tl("ace6-adsp-main: unsafe return blocked; hardware reset required\n");lck_mtx_unlock(&xu_lock);return;}__atomic_store_n(&xu_stop_requested,1,__ATOMIC_RELEASE);xu_stop_locked();lck_mtx_unlock(&xu_lock);
}
void hakios_ace6_usb_quiesce(void){
 if(!hakios_ace6_adsp_can_return()){hakios_tl("ace6-adsp-main: PANIC RETURN BLOCKED; main shutdown unconfirmed; hardware reset required\n");for(;;)__asm__ volatile("wfe");}
 __atomic_store_n(&xu_stop_requested,1,__ATOMIC_RELEASE);
 boolean_t old=ml_set_interrupts_enabled(FALSE);__atomic_store_n(&xu_cleanup_io,1,__ATOMIC_RELEASE);
 xg_restore();
 if(!xu_cleanup_done)xu_quiet=xu_force_halt();xu_ready=0;
 __atomic_store_n(&xu_cleanup_io,0,__ATOMIC_RELEASE);ml_set_interrupts_enabled(old);
 hakios_tl("ace6-usb: quiesced started=%u polls=%u events=%u rx=%llu tx=%llu quiet=%u pages=%u errors=%u\n",
  xu_started_once,xu_polls,xu_events,(unsigned long long)RuntimeDataRxBytes,(unsigned long long)RuntimeDataTxBytes,xu_quiet,xu_dma_pool.live,xu_errors);
 hakios_tl("ace6-gauge: quiesced status=%u good=%u errors=%u reg=%x restored=%u owned=%u T=%x V=%x I=%x F=%x SOC=%x\n",
  xg_code,xg_good,xg_errors,xg_reg,xg_gpio_state.restored,xg_gpio_state.owned,xg_last.temperature,xg_last.voltage,xg_last.current,xg_last.flags,xg_last.soc);
 hakios_tl("ace6-power: quiesced published=%u failed=%u\n",xg_published,xg_publish_failed);
 hakios_tl("ace6-thermal: quiesced polls=%u valid=%u blocks=%x max_mc=%d hottest=%u\n",ar_polls,ar_snapshot.valid,ar_snapshot.block_mask,ar_max_mc,ar_snapshot.hottest);
 for(unsigned b=0;b<4;b++)hakios_tl("ace6-thermal: final b=%u ver=%x ctrl=%x ready=%x mask=%x max_mc=%d errors=%u\n",b,ar_snapshot.blocks[b].version,ar_snapshot.blocks[b].control,ar_snapshot.blocks[b].ready,ar_snapshot.blocks[b].valid_mask,ar_snapshot.blocks[b].maximum,ar_snapshot.blocks[b].errors);
 hakios_tl("ace6-adsp-meta: quiesced code=%u phase=%u calls=%u init=%u setup=%u shutdown=%u pinned=%u zeroed=%u\n",am_result.code,am_result.phase,am_result.calls,am_result.init_accepted,am_result.setup_accepted,am_result.shutdown_accepted,am_result.metadata_pinned,am_zeroed);
}
static bool xu_setup(void){
 for(unsigned i=0;i<sizeof(xu_maps)/sizeof(xu_maps[0]);i++){xu_maps[i].virtual_address=ml_io_map_unmappable((vm_offset_t)xu_maps[i].physical,(vm_size_t)xu_maps[i].size,VM_WIMG_IO);if(!xu_maps[i].virtual_address)return false;}
 xu_dma_pool.virtual_base=(void *)ml_io_map_unmappable((vm_offset_t)ACE6_XUSB_DMA_BASE,(vm_size_t)ACE6_XUSB_DMA_BYTES,VM_WIMG_IO);if(!xu_dma_pool.virtual_base)return false;
 EFI_STATUS s=InitUsbfnAce6XnuDwc3Driver(NULL,NULL);
 hakios_tl("ace6-usb: init status=%llx driver=%llx gate=%u phase=%u core=%x SMMU=%x/%x CB=%u context=%u\n",
  (unsigned long long)s,(unsigned long long)xu_driver_status,xu_gate.code,xu_gate.phase,xu_gate.core_id,xu_gate.smmu_id0,xu_gate.s2cr,xu_context.bank,xu_context.code);
 if(EFI_ERROR(s)||EFI_ERROR(xu_driver_status)||!xu_protocol)return false;Usb=xu_protocol;
 if(EFI_ERROR(Usb->AllocateTransferBuffer(Usb,CHUNK,(void **)&Rx))||EFI_ERROR(Usb->AllocateTransferBuffer(Usb,CHUNK,(void **)&Tx))||
  EFI_ERROR(Usb->AllocateTransferBuffer(Usb,512,(void **)&Ctrl))||EFI_ERROR(Usb->AllocateTransferBuffer(Usb,CHUNK,(void **)&Blob)))return false;
 ace6_usb_crc_table(CrcTable);s=Usb->StartController(Usb);
 hakios_tl("ace6-usb: StartController=%llx\n",(unsigned long long)s);if(EFI_ERROR(s))return false;
 s=Usb->ConfigureEnableEndpoints(Usb,&Device);hakios_tl("ace6-usb: ConfigureEndpoints=%llx\n",(unsigned long long)s);if(EFI_ERROR(s))return false;
 xu_started_once=xu_ready=1;xg_init();ar_init();ag_init();af_init();am_init();ad_init();ma_init();
 hakios_tl("ACE6 XNU USB SERVICE READY; serial=ACE6XNU01 dma=c2000000 bytes=400000 max=10000\n");return true;
}
static bool xu_poll(void){
 xu_polls++;
 if(Phase==Command&&!TxPending){if(ma_allow_gauge())xg_poll();ar_poll();}
 for(unsigned i=0;i<32;i++){
  EFI_USBFN_MESSAGE message;EFI_USBFN_MESSAGE_PAYLOAD payload;UINTN size=sizeof(payload);
  EFI_STATUS s=Usb->EventHandler(Usb,&message,&size,&payload);if(EFI_ERROR(s)){xu_errors++;return false;}
  if(message==EfiUsbMsgNone)break;xu_events++;
  if(message==EfiUsbMsgSetupPacket)Setup(&payload.udr);
  else if(message==EfiUsbMsgBusEventSpeed)Speed=payload.ubs;
  else if(message==EfiUsbMsgBusEventReset||message==EfiUsbMsgBusEventDetach){Configured=FALSE;RxPending=TxPending=BlobValid=FALSE;Phase=Command;Received=BlobBytes=0;}
  else if(message==EfiUsbMsgEndpointStatusChangedRx&&payload.utr.EndpointIndex==1){
   RxPending=FALSE;
   if(Configured&&payload.utr.TransferStatus==UsbTransferStatusComplete){if(payload.utr.Buffer!=Rx||payload.utr.BytesTransferred>CHUNK){xu_errors++;return false;}ReceivedPacket(payload.utr.BytesTransferred);}
   else if(Configured){Phase=Command;BlobValid=FALSE;Reply("FAIL","receive aborted");}
  }else if(message==EfiUsbMsgEndpointStatusChangedTx&&payload.utr.EndpointIndex==1){
   TxPending=FALSE;
   if(payload.utr.TransferStatus!=UsbTransferStatusComplete||payload.utr.BytesTransferred!=TxBytes||payload.utr.Buffer!=Tx){xu_errors++;Phase=Command;BlobValid=FALSE;Receive();}
   else if(Phase==Upload)UploadNext();else Receive();
  }
 }
 ma_tick();return true;
}
static void xu_thread(__unused void *parameter,__unused wait_result_t result){
 lck_mtx_lock(&xu_lock);bool good=xu_setup();if(!good){xu_errors++;__atomic_store_n(&xu_stop_requested,1,__ATOMIC_RELEASE);xu_stop_locked();}lck_mtx_unlock(&xu_lock);
 while(good&&!__atomic_load_n(&xu_stop_requested,__ATOMIC_ACQUIRE)){
  lck_mtx_lock(&xu_lock);if(!__atomic_load_n(&xu_stop_requested,__ATOMIC_ACQUIRE))good=xu_poll();lck_mtx_unlock(&xu_lock);
  if(!good)break;assert_wait_timeout((event_t)&xu_stop_requested,THREAD_UNINT,1,NSEC_PER_MSEC);thread_block(THREAD_CONTINUE_NULL);
 }
 if(!good){__atomic_store_n(&xu_stop_requested,1,__ATOMIC_RELEASE);lck_mtx_lock(&xu_lock);xu_stop_locked();lck_mtx_unlock(&xu_lock);}
 thread_terminate(current_thread());
}
void hakios_ace6_usb_init(void){
 uint32_t enabled=0;thread_t thread;PE_parse_boot_argn("ace6_usb",&enabled,sizeof(enabled));
 if(enabled!=1)return;
 hakios_tl("ace6-usb: runtime worker enabled; kernel topology owns CPU count\n");
 if(kernel_thread_start(xu_thread,NULL,&thread)==KERN_SUCCESS)thread_deallocate(thread);
}
