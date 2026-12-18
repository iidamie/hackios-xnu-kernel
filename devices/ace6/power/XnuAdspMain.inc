// SPDX-License-Identifier: MIT
// Bounded main-firmware start/stop probe. No GLINK clients. USB remains polled.
extern lck_mtx_t hakios_smem_alloc_lock;
#ifndef ACE6_ADSP_RUNTIME
static bool xu_poll(void);
#endif
static struct ab_state ma_state;static struct av_state ma_shared;
static unsigned ma_smem_bad,ma_lock_owned,ma_lock_released;
#ifndef ACE6_ADSP_RUNTIME
static unsigned ma_enabled,ma_pending,ma_running,ma_done;
#endif
static vm_offset_t ma_main_image,ma_hwlock;
static uint32_t ma_main_bytes;
#ifndef ACE6_ADSP_RUNTIME
static vm_offset_t ma_gic;
static uint32_t ma_gic_enable;
#endif
static uint64_t ma_started_ms,ma_ready_ms,ma_stop_ms;
#ifndef ACE6_ADSP_RUNTIME
static int ma_allow_gauge(void){return !ma_running&&!__atomic_load_n(&am_main_unsafe,__ATOMIC_ACQUIRE);}
int hakios_ace6_adsp_can_return(void){return !__atomic_load_n(&am_main_unsafe,__ATOMIC_ACQUIRE);}
static void ma_pump(void){if(Usb&&xu_io_allowed())(void)xu_poll();}
#else
static void ma_pump(void) {}
#endif
static uint32_t ma_sm_read(void *ctx,uint32_t off){(void)ctx;if(!ag_mapping||(off&3)||off>0x200000-4){ma_smem_bad++;return UINT32_MAX;}xu_fence();uint32_t v=*(volatile uint32_t *)(ag_mapping+off);xu_fence();return v;}
static int ma_sm_write(void *ctx,uint32_t off,uint32_t v){
 (void)ctx;int allowed=ma_shared.allocating&&ma_lock_owned&&((off>=ma_shared.entry&&off-ma_shared.entry<360)||off==ma_shared.partition+12);
 if(ma_shared.published&&(off==ma_shared.item+4||off==ma_shared.item+16||off==ma_shared.item+36))allowed=1;
 if(!allowed||!ag_mapping||(off&3)||off>0x200000-4){ma_smem_bad++;return 0;}
 *(volatile uint32_t *)(ag_mapping+off)=v;__asm__ volatile("dsb oshst":::"memory");return 1;
}
static void ma_barrier(void *ctx){(void)ctx;__asm__ volatile("dsb osh":::"memory");}
static void ma_ring(void *ctx){(void)ctx;xu_fence();*(volatile uint32_t *)(ad_maps[3].va+0xc)=0x30002;xu_fence();}
static struct av_io ma_share_io={NULL,ma_sm_read,ma_sm_write,ma_barrier,ma_ring};
static int ma_allocate(void *ctx){
 (void)ctx;if(!ma_hwlock)return 0;
#ifndef ACE6_ADSP_RUNTIME
 if(!ag_enabled||ag_observed.code)return 0;
#endif
 lck_mtx_lock(&hakios_smem_alloc_lock);
 for(unsigned i=0;i<10000;i++){*(volatile uint32_t *)ma_hwlock=1;xu_fence();if(*(volatile uint32_t *)ma_hwlock==1){ma_lock_owned=1;break;}ad_delay(NULL,10);}
 if(ma_lock_owned){av_allocate(&ma_share_io,&ma_shared);if(*(volatile uint32_t *)ma_hwlock==1){*(volatile uint32_t *)ma_hwlock=0;xu_fence();ma_lock_released=1;}ma_lock_owned=0;}
 lck_mtx_unlock(&hakios_smem_alloc_lock);
 hakios_tl("ace6-adsp-main: SMEM code=%u part=%x entry=%x item=%x after=%x published=%u lock_released=%u bad=%u\n",ma_shared.code,ma_shared.partition,ma_shared.entry,ma_shared.item,ma_shared.after,ma_shared.published,ma_lock_released,ma_smem_bad);
 return ma_lock_released&&!ma_shared.code&&ma_shared.published&&!ma_smem_bad;
}
static int ma_load(void *ctx){
 (void)ctx;volatile uint8_t *base=(void *)ma_main_image;if(!base||am_main.code||am_main.target!=0x9ee00000||am_main.memory_bytes!=0x5080000)return 0;
 for(unsigned n=0;n<am_main.segments;n++){
  const struct ai_segment *s=&am_main.segment[n];volatile uint8_t *dst=base+s->offset;unsigned at=0;
  if(!(s->offset&7)){for(;s->memory-at>=8;at+=8){*(volatile uint64_t *)(dst+at)=0;if(!(at&65535))ma_pump();}}
  for(;at<s->memory;at++){dst[at]=0;if(!(at&65535))ma_pump();}
  at=0;if(!(s->offset&7))for(;s->bytes-at>=8;at+=8){uint64_t v;memcpy(&v,ad_source+s->source+at,8);*(volatile uint64_t *)(dst+at)=v;if(!(at&65535))ma_pump();}
  for(;at<s->bytes;at++){dst[at]=ad_source[s->source+at];if(!(at&65535))ma_pump();}
  __asm__ volatile("dsb sy":::"memory");af_digest_decl(digest);af_digest_init(digest);uint64_t scratch[128];uint8_t actual[32],expected[32];
  for(at=0;at<s->bytes;){unsigned count=s->bytes-at;if(count>sizeof(scratch))count=sizeof(scratch);unsigned i=0;
   if(!((s->offset+at)&7))for(;count-i>=8;i+=8)scratch[i/8]=*(volatile uint64_t *)(dst+at+i);
   for(;i<count;i++)((uint8_t *)scratch)[i]=dst[at+i];af_digest_update(digest,scratch,count);at+=count;if(!(at&65535))ma_pump();
  }
  af_digest_final(digest,actual);af_xnu_digest(ad_source+s->source,s->bytes,expected);if(memcmp(actual,expected,32))return 0;
  at=s->bytes;for(;at<s->memory&&((s->offset+at)&7);at++)if(dst[at])return 0;
  for(;s->memory-at>=8;at+=8){if(*(volatile uint64_t *)(dst+at))return 0;if(!(at&65535))ma_pump();}
  for(;at<s->memory;at++)if(dst[at])return 0;
  ma_main_bytes+=s->bytes;hakios_tl("ace6-adsp-main: segment=%u target=%x file=%x memory=%x SHA256/zero PASS\n",s->index,am_main.target+s->offset,s->bytes,s->memory);ma_pump();
 }
 am_main_authorized=1;return !ma_smem_bad;
}
static int ma_ready(void *ctx){
 (void)ctx;ma_started_ms=xu_uptime_ms();ma_ring(NULL);uint64_t end=ma_started_ms+5000;
 while(xu_uptime_ms()<end){if(av_sync(&ma_share_io,&ma_shared)){if(ma_shared.state&1)break;if(ma_shared.ready&&!ma_shared.stop_ack){ma_ready_ms=xu_uptime_ms()-ma_started_ms;hakios_tl("ace6-adsp-main: READY state=%x remote=%x features=%x elapsed_ms=%llu\n",ma_shared.state,ma_shared.remote,ma_shared.features,(unsigned long long)ma_ready_ms);return 1;}}ma_pump();ad_delay(NULL,500);}
 hakios_tl("ace6-adsp-main: READY NOT CONFIRMED state=%x remote=%x polls=%u\n",ma_shared.state,ma_shared.remote,ma_shared.polls);return 0;
}
static int ma_stop(void *ctx){
 (void)ctx;unsigned ack=0;if(av_stop(&ma_share_io,&ma_shared)){uint64_t start=xu_uptime_ms(),end=start+5000;while(xu_uptime_ms()<end){if(av_sync(&ma_share_io,&ma_shared)){if(ma_shared.stop_ack){ack=1;break;}if(ma_shared.state&1)break;}ma_pump();ad_delay(NULL,500);}ma_stop_ms=xu_uptime_ms()-start;av_stop_clear(&ma_share_io,&ma_shared);}
 hakios_tl("ace6-adsp-main: STOP requested=%u ack=%u state=%x elapsed_ms=%llu\n",ma_shared.stop_requested,ack,ma_shared.state,(unsigned long long)ma_stop_ms);return ack;
}
static int ma_finish(void *ctx){
 (void)ctx;ad_state.shutdown=ma_state.dtb_shutdown;return ad_finish(NULL);
}
#ifndef ACE6_ADSP_RUNTIME
static void ma_probe(void){
 ma_running=1;ma_pending=0;ma_state.code=20;ad_enabled=1;
 ad_source=(const void *)ml_static_ptovirt(ACE6_ADSP_FW_BASE);static const uint8_t expected[32]=ACE6_ADSP_FW_SHA256_BYTES;struct af_result fresh;
 af_validate(ad_source,ACE6_ADSP_FW_BYTES,expected,af_xnu_digest,&fresh);if(fresh.code)goto done;
 ai_plan_make(ad_source,ACE6_ADSP_FW_BYTES,0,&am_main);ai_plan_make(ad_source,ACE6_ADSP_FW_BYTES,1,&am_dtb);ma_state.code=21;
 if(am_main.code||am_dtb.code||am_main.metadata_bytes>AP_METADATA_SLOT||am_dtb.metadata_bytes>AP_METADATA_SLOT||am_main.memory_bytes!=0x5080000)goto done;
 for(unsigned i=0;i<4;i++){ad_maps[i].va=ml_io_map_unmappable(ad_maps[i].pa,ad_maps[i].size,VM_WIMG_IO);if(!ad_maps[i].va){ma_state.code=22;goto done;}}
 ma_hwlock=ml_io_map_unmappable(0x1f43000,0x1000,VM_WIMG_IO);ma_gic=ml_io_map_unmappable(0x16000000,0x1000,VM_WIMG_IO);ma_state.code=23;if(!ma_hwlock||!ma_gic)goto done;
 ma_gic_enable=*(volatile uint32_t *)(ma_gic+0x120);if(ma_gic_enable&(1u<<5)){ma_state.code=24;goto done;} // IPCC SPI 261 stays masked; no GIC writes.
 am_mapping=ml_io_map_unmappable(AP_METADATA_BASE,AP_METADATA_BYTES,VM_WIMG_IO);ad_image=ml_io_map_unmappable(am_dtb.target,am_dtb.memory_bytes,VM_WIMG_IO);ma_main_image=ml_io_map_unmappable(am_main.target,am_main.memory_bytes,VM_WIMG_IO);ma_state.code=25;if(!am_mapping||!ad_image||!ma_main_image)goto done;
 volatile uint8_t *meta=(void *)am_mapping;for(unsigned i=0;i<AP_METADATA_BYTES;i++)meta[i]=0;
 for(unsigned i=0;i<am_dtb.metadata_bytes;i++)meta[i]=ad_source[am_dtb.metadata+i];for(unsigned i=0;i<am_main.metadata_bytes;i++)meta[AP_METADATA_SLOT+i]=ad_source[am_main.metadata+i];__asm__ volatile("dsb sy":::"memory");
 ma_state.code=26;for(unsigned i=0;i<AP_METADATA_BYTES;i++){uint8_t v=0;if(i<am_dtb.metadata_bytes)v=ad_source[am_dtb.metadata+i];else if(i>=AP_METADATA_SLOT&&i-AP_METADATA_SLOT<am_main.metadata_bytes)v=ad_source[am_main.metadata+i-AP_METADATA_SLOT];if(meta[i]!=v)goto done;}
 am_auth_profile=am_main_profile=1;struct ab_io io={{NULL,am_smc},NULL,ad_prepare,ad_load,ma_load,ma_allocate,ma_ready,ma_stop,ma_finish};ab_run(&io,&ma_state);am_auth_authorized=am_main_authorized=0;
 if(ad_aop_locked){lck_mtx_unlock(&hakios_aop_mailbox_lock);ad_aop_locked=0;}
done:
 ma_running=0;ma_done=1;
 hakios_tl("ace6-adsp-main: RESULT code=%u phase=%u calls=%u dtb_auth=%u main_init=%u main_setup=%u main_loaded=%u shared=%u main_auth=%u ready=%u stop_ack=%u main_down=%u dtb_down=%u pinned=%u finished=%u return_allowed=%u\n",ma_state.code,ma_state.phase,ma_state.calls,ma_state.dtb_auth,ma_state.main_init,ma_state.main_setup,ma_state.main_loaded,ma_state.shared,ma_state.main_auth,ma_state.ready,ma_state.stop_ack,ma_state.main_shutdown,ma_state.dtb_shutdown,ma_state.pinned,ma_state.finished,hakios_ace6_adsp_can_return());
 hakios_tl("ace6-adsp-main: cleanup zeroed=%u bad_io=%u smem_bad=%u main_bytes=%u qmp_on=%u off=%u pending=%u closed=%u\n",ad_metadata_zeroed,ad_bad,ma_smem_bad,ma_main_bytes,ad_qmp.on_sent,ad_qmp.off_sent,ad_qmp.pending,ad_qmp.closed);
 if(!ma_state.code)hakios_tl("ACE6 MAIN ADSP BOOT PASS; SMP2P ready/stop and both PAS shutdowns verified; no GLINK clients.\n");
}
static void ma_init(void){uint32_t enabled=0;PE_parse_boot_argn("ace6_adsp_main",&enabled,sizeof(enabled));if(enabled==1)ma_enabled=ma_pending=1;}
static void ma_tick(void){if(ma_enabled&&ma_pending&&!ma_running&&xu_io_allowed()&&Configured&&Phase==Command&&!TxPending&&RuntimeDataRxBytes>=65536&&RuntimeDataTxBytes>=65536)ma_probe();}
static int xu_adsp_main_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes){
 if(!ma_enabled||bytes<56)return 0;int n;
 if(AsciiStrCmp(name,"adsp-main")==0)n=snprintf(out,bytes,"s=%x p=%x a=%x r=%x k=%x m=%x d=%x o=%x",ma_state.code,ma_state.phase,ma_state.main_auth,ma_state.ready,ma_state.stop_ack,ma_state.main_shutdown,ma_state.dtb_shutdown,ma_state.pinned);
 else if(AsciiStrCmp(name,"adsp-ready")==0)n=snprintf(out,bytes,"done=%x run=%x state=%x rx=%x item=%x safe=%x",ma_done,ma_running,ma_shared.state,ma_shared.remote,ma_shared.item,hakios_ace6_adsp_can_return());
 else if(AsciiStrCmp(name,"adsp-call")==0)n=snprintf(out,bytes,"s=%x v=%llx c=%llx",(unsigned)ma_state.last.status,(unsigned long long)ma_state.last.value,(unsigned long long)ma_state.last.context);
 else return 0;return n>=0&&(UINTN)n<bytes;
}
#endif
