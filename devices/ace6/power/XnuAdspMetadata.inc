// SPDX-License-Identifier: MIT
// Shared PAS 0x24 transport. DTB AUTH is gated by a verified V58 destination.
#ifdef ACE6_DIRECT_SCM
#include <sys/annibale_scm.h>
#endif
static struct ai_plan am_main,am_dtb;
static vm_offset_t am_mapping;
#ifndef ACE6_ADSP_RUNTIME
static struct ap_result am_result;
static unsigned am_enabled,am_zeroed,am_revalidated;
#endif
static unsigned am_auth_profile,am_auth_authorized,am_main_profile,am_main_authorized;
static uint32_t am_main_unsafe;
static struct ap_reply __attribute__((noinline)) am_smc(void *ctx,struct ap_request q){
 (void)ctx;struct ap_reply r={0};
 if(!((q.function==0x42000601&&q.arginfo==1&&(q.first==0x02000201||q.first==0x02000202||q.first==0x02000206||(am_auth_profile&&q.first==0x02000205)))||
      (q.function==0x42000207&&q.arginfo==1&&(q.first==0x24||(am_main_profile&&q.first==1)))||
      (q.function==0x42000201&&q.arginfo==0x82&&q.first==0x24&&q.second==AP_METADATA_BASE&&!q.third)||
      (q.function==0x42000202&&q.arginfo==3&&q.first==0x24&&q.second==0x9ed80000&&q.third==am_dtb.memory_bytes)||
      (q.function==0x42000206&&q.arginfo==1&&q.first==0x24)||
      (am_auth_authorized&&q.function==0x42000205&&q.arginfo==1&&q.first==0x24&&!q.second&&!q.third)||
      (am_main_profile&&q.function==0x42000201&&q.arginfo==0x82&&q.first==1&&q.second==AP_METADATA_BASE+AP_METADATA_SLOT&&!q.third)||
      (am_main_profile&&q.function==0x42000202&&q.arginfo==3&&q.first==1&&q.second==0x9ee00000&&q.third==0x5080000)||
      (am_main_profile&&q.function==0x42000206&&q.arginfo==1&&q.first==1&&!q.second&&!q.third)||
      (am_main_authorized&&q.function==0x42000205&&q.arginfo==1&&q.first==1&&!q.second&&!q.third))){r.status=-1;return r;}
 if(q.function==0x42000205&&q.first==1)__atomic_store_n(&am_main_unsafe,1,__ATOMIC_RELEASE);
#if defined(ACE6_ADSP_RUNTIME) || defined(ACE6_DIRECT_SCM)
 const uint64_t args[] = {q.first, q.second, q.third, 0};
 Sm8750SmcResult reply;
 int32_t status = annibale_scm_call(q.function, q.arginfo, args, &reply);
 r = (struct ap_reply){status, reply.x1, reply.x2, reply.x3, reply.calls};
#else
 uint64_t session=0;
 for(unsigned i=0;i<64;i++){
  register uint64_t x0 __asm__("x0")=i?1:q.function;
  register uint64_t x1 __asm__("x1")=q.arginfo,x2 __asm__("x2")=q.first,x3 __asm__("x3")=q.second,x4 __asm__("x4")=q.third;
  register uint64_t x5 __asm__("x5")=0,x6 __asm__("x6")=session,x7 __asm__("x7")=0;
  __asm__ volatile("dsb sy\n\tsmc #0\n\tdsb sy": "+r"(x0),"+r"(x1),"+r"(x2),"+r"(x3),"+r"(x4),"+r"(x5),"+r"(x6),"+r"(x7)::"x8","x9","x10","x11","x12","x13","x14","x15","x16","x17","memory");
  session=x6;r=(struct ap_reply){(int64_t)x0,x1,x2,x3,i+1};if(x0!=1)break;
 }
#endif
 hakios_tl("ace6-adsp-meta: SMC fn=%x info=%x arg=%llx/%llx/%llx status=%lld value=%llx context=%llx flags=%llx calls=%u\n",q.function,q.arginfo,(unsigned long long)q.first,(unsigned long long)q.second,(unsigned long long)q.third,(long long)r.status,(unsigned long long)r.value,(unsigned long long)r.context,(unsigned long long)r.flags,r.calls);
 if(q.function==0x42000206&&q.first==1&&ap_done(r))__atomic_store_n(&am_main_unsafe,0,__ATOMIC_RELEASE);
 return r;
}
#ifndef ACE6_ADSP_RUNTIME
static void am_init(void){
 uint32_t enabled=0;PE_parse_boot_argn("ace6_adsp_metadata",&enabled,sizeof(enabled));if(enabled!=1)return;am_enabled=1;am_result.code=10;
 if(!af_enabled||af_observed.code||!ap_workspace(0xc0000000,8,0x4000000,ACE6_XUSB_DMA_BASE,ACE6_XUSB_DMA_BYTES,AP_METADATA_BASE,AP_METADATA_BYTES))return;
 const uint8_t *p=(const void *)ml_static_ptovirt((vm_offset_t)ACE6_ADSP_FW_BASE);static const uint8_t expected[32]=ACE6_ADSP_FW_SHA256_BYTES;struct af_result fresh;
 af_validate(p,ACE6_ADSP_FW_BYTES,expected,af_xnu_digest,&fresh);if(fresh.code)return;am_revalidated=1;
 ai_plan_make(p,ACE6_ADSP_FW_BYTES,0,&am_main);ai_plan_make(p,ACE6_ADSP_FW_BYTES,1,&am_dtb);
 hakios_tl("ace6-adsp-meta: plan main=%u/%u/%x/%x dtb=%u/%u/%x/%x metadata=%u/%u\n",am_main.code,am_main.segments,am_main.link_base,am_main.memory_bytes,am_dtb.code,am_dtb.segments,am_dtb.link_base,am_dtb.memory_bytes,am_main.metadata_bytes,am_dtb.metadata_bytes);
 am_result.code=11;if(am_main.code||am_dtb.code||am_main.metadata_bytes>AP_METADATA_SLOT||am_dtb.metadata_bytes>AP_METADATA_SLOT)return;
 am_mapping=ml_io_map_unmappable(AP_METADATA_BASE,AP_METADATA_BYTES,VM_WIMG_IO);am_result.code=12;if(!am_mapping)return;
 volatile uint8_t *meta=(volatile uint8_t *)am_mapping;
 for(unsigned i=0;i<AP_METADATA_BYTES;i++)meta[i]=0;
 for(unsigned i=0;i<am_dtb.metadata_bytes;i++)meta[i]=p[am_dtb.metadata+i];
 __asm__ volatile("dsb sy":::"memory");
 am_result.code=13;for(unsigned i=0;i<AP_METADATA_BYTES;i++)if(meta[i]!=(i<am_dtb.metadata_bytes?p[am_dtb.metadata+i]:0))return;
 struct ap_io io={NULL,am_smc};ap_dtb_metadata(&io,AP_METADATA_BASE,am_dtb.metadata_bytes,am_dtb.target,am_dtb.memory_bytes,&am_result);
 if(am_result.shutdown_accepted&&!am_result.metadata_pinned){for(unsigned i=0;i<AP_METADATA_BYTES;i++)meta[i]=0;__asm__ volatile("dsb sy":::"memory");am_zeroed=1;for(unsigned i=0;i<AP_METADATA_BYTES;i++)if(meta[i])am_zeroed=0;if(!am_zeroed)am_result.code=14;}
 hakios_tl("ace6-adsp-meta: result code=%u phase=%u calls=%u available=%x init=%u setup=%u shutdown=%u pinned=%u zeroed=%u revalidated=%u\n",am_result.code,am_result.phase,am_result.calls,am_result.available,am_result.init_accepted,am_result.setup_accepted,am_result.shutdown_accepted,am_result.metadata_pinned,am_zeroed,am_revalidated);
 if(!am_result.code)hakios_tl("ACE6 ADSP DTB METADATA PASS; INIT/MEM_SETUP/SHUTDOWN verified; no firmware executed.\n");
}
static int xu_adsp_metadata_getvar(CHAR8 *out,UINTN bytes){
 if(!am_enabled||bytes<56)return 0;int n=snprintf(out,bytes,"s=%x p=%x n=%x a=%x i=%x m=%x d=%x o=%x z=%x",am_result.code,am_result.phase,am_result.calls,am_result.available,am_result.init_accepted,am_result.setup_accepted,am_result.shutdown_accepted,am_result.metadata_pinned,am_zeroed);return n>=0&&(UINTN)n<bytes;
}
#endif
