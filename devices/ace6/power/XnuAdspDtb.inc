// SPDX-License-Identifier: MIT
// Sun DTB authentication and AOSS mailbox transport.
extern lck_mtx_t hakios_rsc_lock,hakios_aop_mailbox_lock;
struct ad_map {uint64_t pa,size;vm_offset_t va;};
static struct ad_map ad_maps[]={{0x81c60000,0x20000,0},{0x16520000,0x2000,0},{0xc300000,0x1000,0},{0x406000,0x1000,0}};
#ifndef ACE6_ADSP_RUNTIME
static struct ax_power ad_power;
#endif
static struct aq_state ad_qmp;static struct ad_result ad_state;
static vm_offset_t ad_image;static const uint8_t *ad_source;static unsigned ad_enabled,ad_bad,ad_loaded_bytes,ad_metadata_zeroed,ad_aop_locked;
static uint32_t ad_read(void *ctx,uint64_t a){
 (void)ctx;if(!xu_io_allowed()||a&3){ad_bad++;return UINT32_MAX;}
 for(unsigned i=0;i<4;i++)if(a>=ad_maps[i].pa&&a-ad_maps[i].pa<=ad_maps[i].size-4){xu_fence();uint32_t v=*(volatile uint32_t *)(ad_maps[i].va+(vm_offset_t)(a-ad_maps[i].pa));xu_fence();return v;}
 ad_bad++;return UINT32_MAX;
}
static void ad_write(void *ctx,uint64_t a,uint32_t value){
 (void)ctx;int allowed=0;if(!xu_io_allowed()){ad_bad++;return;}
 if(a==0x40600c&&value==0)allowed=1;
 if((a==0xc300010||a==0xc300018||a==0xc300024||a==0xc30002c)&&(value==0xffff||value==0xffff0000))allowed=1;
 if(ad_qmp.frame_bytes==AQ_ADSP_FRAME&&ad_qmp.box>=AQ_HEADER&&ad_qmp.box<=AQ_BYTES-4-AQ_ADSP_FRAME&&a>=AQ_BASE+ad_qmp.box&&a<=AQ_BASE+ad_qmp.box+AQ_ADSP_FRAME&&!(a&3))allowed=1;
#ifndef ACE6_ADSP_RUNTIME
 if(a==0x16520d00||a==0x16520d08)allowed=1;
 static const unsigned off[]={0x20,0x24,0x2c,0x34,0x38,0x3c,0x4c,0x50,0x54,0x64,0x68,0x6c};
 if(ad_power.tcs<3)for(unsigned i=0;i<12;i++)if(a==0x16520d00+0x2a0*ad_power.tcs+off[i])allowed=1;
#endif
 if(!allowed||a&3){ad_bad++;return;}
 for(unsigned i=0;i<4;i++)if(a>=ad_maps[i].pa&&a-ad_maps[i].pa<=ad_maps[i].size-4){xu_fence();*(volatile uint32_t *)(ad_maps[i].va+(vm_offset_t)(a-ad_maps[i].pa))=value;xu_fence();return;}
 ad_bad++;
}
static void ad_delay(void *ctx,unsigned us){(void)ctx;if(us>1000){ad_bad++;return;}delay_for_interval(us,NSEC_PER_USEC);}
static const struct aq_io ad_mailbox={NULL,ad_read,ad_write,ad_delay};
static int ad_prepare(void *ctx){
 (void)ctx;
#ifndef ACE6_ADSP_RUNTIME
 struct ax_io power_bus={NULL,ad_read,ad_write,ad_delay};
 lck_mtx_lock(&hakios_rsc_lock);ax_vote(&power_bus,&ad_power);lck_mtx_unlock(&hakios_rsc_lock);
 hakios_tl("ace6-adsp-power: code=%u version=%x config=%x tcs=%u triggered=%u restored=%u status=%x/%x/%x votes=%x:%u/%x:%u/%x:%u\n",ad_power.code,ad_power.version,ad_power.config,ad_power.tcs,ad_power.triggered,ad_power.restored,ad_power.status[0],ad_power.status[1],ad_power.status[2],ad_power.address[0],ad_power.position[0],ad_power.address[1],ad_power.position[1],ad_power.address[2],ad_power.position[2]);
 if(ad_power.code||!ad_power.restored||ad_bad)return 0;
#endif
 lck_mtx_lock(&hakios_aop_mailbox_lock);ad_aop_locked=1;
 int open=aq_open(&ad_mailbox,&ad_qmp,AQ_ADSP_FRAME);
 int on=open&&aq_send(&ad_mailbox,&ad_qmp,1);
 hakios_tl("ace6-adsp-qmp: open=%u on=%u code=%u box=%x size=%x link_owned=%u channel_owned=%u pending=%u\n",open,on,ad_qmp.code,ad_qmp.box,ad_qmp.size,ad_qmp.link_owned,ad_qmp.channel_owned,ad_qmp.pending);
 return on&&!ad_bad;
}
static int ad_load(void *ctx){
 (void)ctx;if(!ad_image||am_dtb.code||am_dtb.target!=0x9ed80000||am_dtb.memory_bytes!=0x27000)return 0;
 volatile uint8_t *dst=(volatile uint8_t *)ad_image;
 for(unsigned i=0;i<am_dtb.memory_bytes;i++)dst[i]=0;
 for(unsigned n=0;n<am_dtb.segments;n++){
  const struct ai_segment *s=&am_dtb.segment[n];for(unsigned i=0;i<s->bytes;i++)dst[s->offset+i]=ad_source[s->source+i];
  __asm__ volatile("dsb sy":::"memory");af_digest_decl(digest);af_digest_init(digest);uint8_t scratch[1024],actual[32],expected[32];
  for(unsigned at=0;at<s->bytes;){unsigned bytes=s->bytes-at;if(bytes>sizeof(scratch))bytes=sizeof(scratch);for(unsigned i=0;i<bytes;i++)scratch[i]=dst[s->offset+at+i];af_digest_update(digest,scratch,bytes);at+=bytes;}
  af_digest_final(digest,actual);af_xnu_digest(ad_source+s->source,s->bytes,expected);if(memcmp(actual,expected,32))return 0;
  for(unsigned i=s->bytes;i<s->memory;i++)if(dst[s->offset+i])return 0;ad_loaded_bytes+=s->bytes;
 }
 // No destination reads or writes are performed after AUTH_AND_RESET.
 am_auth_authorized=1;hakios_tl("ace6-adsp-dtb: target=%x memory=%x bytes=%u SHA256 readback verified\n",am_dtb.target,am_dtb.memory_bytes,ad_loaded_bytes);return 1;
}
static int ad_finish(void *ctx){
 (void)ctx;int ok=1;
 if(ad_aop_locked){
  ok=aq_reap(&ad_mailbox,&ad_qmp);
  if(ok&&ad_qmp.on_sent&&!ad_qmp.off_sent){
   ok=aq_send(&ad_mailbox,&ad_qmp,0);
   if(!ok&&ad_qmp.pending)ok=aq_reap(&ad_mailbox,&ad_qmp);
  }
  if(!aq_close(&ad_mailbox,&ad_qmp))ok=0;
  lck_mtx_unlock(&hakios_aop_mailbox_lock);ad_aop_locked=0;
 }
 if(ad_state.shutdown||ad_state.phase<4){volatile uint8_t *p=(void *)am_mapping;for(unsigned i=0;i<AP_METADATA_BYTES;i++)p[i]=0;__asm__ volatile("dsb sy":::"memory");ad_metadata_zeroed=1;for(unsigned i=0;i<AP_METADATA_BYTES;i++)if(p[i])ad_metadata_zeroed=0;}
 return ok&&ad_metadata_zeroed&&!ad_bad;
}
#ifndef ACE6_ADSP_RUNTIME
static void ad_init(void){
 uint32_t option=0;PE_parse_boot_argn("ace6_adsp_dtb_auth",&option,sizeof(option));if(option!=1)return;ad_enabled=1;ad_state.code=20;
 if(!af_enabled||af_observed.code||!ap_workspace(0xc0000000,8,0x4000000,ACE6_XUSB_DMA_BASE,ACE6_XUSB_DMA_BYTES,AP_METADATA_BASE,AP_METADATA_BYTES))return;
 ad_source=(const void *)ml_static_ptovirt(ACE6_ADSP_FW_BASE);static const uint8_t expected[32]=ACE6_ADSP_FW_SHA256_BYTES;struct af_result fresh;
 af_validate(ad_source,ACE6_ADSP_FW_BYTES,expected,af_xnu_digest,&fresh);if(fresh.code)return;
 ai_plan_make(ad_source,ACE6_ADSP_FW_BYTES,0,&am_main);ai_plan_make(ad_source,ACE6_ADSP_FW_BYTES,1,&am_dtb);ad_state.code=21;if(am_main.code||am_dtb.code||am_dtb.metadata_bytes>AP_METADATA_SLOT||am_dtb.memory_bytes!=0x27000)return;
 for(unsigned i=0;i<4;i++){ad_maps[i].va=ml_io_map_unmappable(ad_maps[i].pa,ad_maps[i].size,VM_WIMG_IO);if(!ad_maps[i].va){ad_state.code=22;return;}}
 am_mapping=ml_io_map_unmappable(AP_METADATA_BASE,AP_METADATA_BYTES,VM_WIMG_IO);ad_image=ml_io_map_unmappable(am_dtb.target,am_dtb.memory_bytes,VM_WIMG_IO);if(!am_mapping||!ad_image){ad_state.code=22;return;}
 volatile uint8_t *meta=(void *)am_mapping;for(unsigned i=0;i<AP_METADATA_BYTES;i++)meta[i]=0;for(unsigned i=0;i<am_dtb.metadata_bytes;i++)meta[i]=ad_source[am_dtb.metadata+i];__asm__ volatile("dsb sy":::"memory");
 ad_state.code=23;for(unsigned i=0;i<AP_METADATA_BYTES;i++)if(meta[i]!=(i<am_dtb.metadata_bytes?ad_source[am_dtb.metadata+i]:0))return;
 am_auth_profile=1;struct ad_io io={{NULL,am_smc},ad_prepare,ad_load,ad_finish,NULL};ad_dtb_run(&io,am_dtb.memory_bytes,&ad_state);am_auth_authorized=0;
 // A failed/uncertain secure call keeps data/power pinned until reset.
 if(ad_aop_locked){lck_mtx_unlock(&hakios_aop_mailbox_lock);ad_aop_locked=0;}
 hakios_tl("ace6-adsp-dtb: result code=%u phase=%u calls=%u available=%x prepared=%u init=%u setup=%u loaded=%u authenticated=%u shutdown=%u pinned=%u finished=%u zeroed=%u bad_io=%u\n",ad_state.code,ad_state.phase,ad_state.calls,ad_state.available,ad_state.prepared,ad_state.init,ad_state.setup,ad_state.loaded,ad_state.authenticated,ad_state.shutdown,ad_state.pinned,ad_state.finished,ad_metadata_zeroed,ad_bad);
 hakios_tl("ace6-adsp-qmp: final on=%u off=%u pending=%u closed=%u code=%u; operating power votes retained until reset\n",ad_qmp.on_sent,ad_qmp.off_sent,ad_qmp.pending,ad_qmp.closed,ad_qmp.code);
 if(!ad_state.code)hakios_tl("ACE6 ADSP DTB AUTH PASS; image verified, authenticated and shut down; no main ADSP executed.\n");
}
static int xu_adsp_dtb_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes){
 if(!ad_enabled||bytes<56)return 0;int n;
 if(AsciiStrCmp(name,"adsp-dtb")==0)n=snprintf(out,bytes,"s=%x p=%x i=%x m=%x w=%x a=%x d=%x o=%x z=%x",ad_state.code,ad_state.phase,ad_state.init,ad_state.setup,ad_state.loaded,ad_state.authenticated,ad_state.shutdown,ad_state.pinned,ad_metadata_zeroed);
 else if(AsciiStrCmp(name,"adsp-power")==0)n=snprintf(out,bytes,"s=%x t=%x k=%x r=%x a=%x/%x/%x",ad_power.code,ad_power.tcs,ad_power.triggered,ad_power.restored,ad_power.status[0],ad_power.status[1],ad_power.status[2]);
 else if(AsciiStrCmp(name,"adsp-qmp")==0)n=snprintf(out,bytes,"s=%x b=%x n=%x on=%x off=%x p=%x c=%x",ad_qmp.code,ad_qmp.box,ad_qmp.size,ad_qmp.on_sent,ad_qmp.off_sent,ad_qmp.pending,ad_qmp.closed);
 else return 0;return n>=0&&(UINTN)n<bytes;
}
#endif
