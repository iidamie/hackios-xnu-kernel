// SPDX-License-Identifier: MIT
// Ported from the Ace 6 device's V66 button driver.
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <libkern/libkern.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <sys/board/input.h>
#include <sys/sysctl.h>
#include <sys/systm.h>
#include "log.h"
#include "ScreenshotChord.h"
extern vm_offset_t ml_io_map(vm_offset_t,vm_size_t);
extern kern_return_t thread_terminate(thread_t);

// ---- Ace6Buttons.h ----
// SPDX-License-Identifier: MIT
// Ace6 FDT + Android key events: PON SID0/1300 power, RESIN volume-up;
// PM8550 SID1 GPIO6 (8d00), active-low, volume-down. SPMI arbiter v7.
// PMIC transactions are READ ONLY: only observer READ command words are written.
#ifndef ACE6_BUTTONS_H
#define ACE6_BUTTONS_H
#include <stdint.h>
struct ace6_buttons_io {
 void *ctx;uint32_t (*read)(void *,uint64_t);
 void (*write)(void *,uint64_t,uint32_t);void (*delay)(void *,uint32_t);
 int (*begin)(void *);void (*end)(void *);
};
enum ace6_buttons_code {Ace6ButtonsReady,Ace6ButtonsVersion,Ace6ButtonsMapping,
 Ace6ButtonsTransfer,Ace6ButtonsIdentity,Ace6ButtonsPinConfig};
struct ace6_buttons_hw {
 uint32_t code,phase,arb_id,groups,apid[2],owner[2],matches[2],preferred[2];
 uint32_t bound,last_status,reads,failed;
 uint8_t type[2],subtype[2],gpio[7],pon_status,gpio_status;
};
static int ace6_buttons_reg_allowed(unsigned p,unsigned reg) {
 return p<2&&(reg==4||reg==5||reg==0x10||(p==1&&reg>=0x40&&reg<=0x46));
}
static int ace6_buttons_read(struct ace6_buttons_io *io,struct ace6_buttons_hw *h,
 unsigned p,unsigned reg,uint8_t *out) {
 if(!io||!h||!out||!h->bound||!ace6_buttons_reg_allowed(p,reg)||h->apid[p]>=h->groups||!io->begin||!io->end)return 0;
 if(!io->begin(io->ctx))return 0;
 uint64_t a=UINT64_C(0xc440000)+0x20*h->apid[p];int ok=0;
 uint64_t start=mach_absolute_time(),ns=0ULL;
 h->reads++;
 io->write(io->ctx,a,(UINT32_C(1)<<27)|(reg<<4));
 for(;;){
  h->last_status=io->read(io->ctx,a+8);
  if(h->last_status==UINT32_MAX)break;
  if(h->last_status&1){
   if(!(h->last_status&14)){uint32_t value=io->read(io->ctx,a+0x18);if(value!=UINT32_MAX){*out=(uint8_t)value;ok=1;}}
   break;
  }
  absolutetime_to_nanoseconds(mach_absolute_time()-start,&ns);
  if(ns>=2000000ULL)break;
  __builtin_arm_yield();
 }
 io->end(io->ctx);if(!ok)h->failed++;return ok;
}
static int ace6_buttons_poll(struct ace6_buttons_io *io,struct ace6_buttons_hw *h,unsigned *mask){
 if(!ace6_buttons_read(io,h,0,0x10,&h->pon_status)||!ace6_buttons_read(io,h,1,0x10,&h->gpio_status))return 0;
 *mask=((h->pon_status&0x80)?1U:0U)|((h->pon_status&0x40)?2U:0U)|((h->gpio_status&1)?0U:4U);return 1;
}
static int ace6_buttons_setup(struct ace6_buttons_io *io,struct ace6_buttons_hw *h){
 *h=(struct ace6_buttons_hw){0};h->phase=1;
 h->arb_id=io->read(io->ctx,0xc400000);h->groups=io->read(io->ctx,0xc400004)&2047;
 if(h->arb_id<0x70000000U||h->arb_id>=0x80000000U||!h->groups||h->groups>1024){h->code=Ace6ButtonsVersion;return 0;}
 h->phase=2;
 for(unsigned i=0;i<h->groups;i++){
  uint32_t map=io->read(io->ctx,UINT64_C(0xc402000)+4*i);
  if(map==UINT32_MAX){h->code=Ace6ButtonsMapping;return 0;}
  if(!map)continue;unsigned id=(map>>8)&4095,p;
  if(id==0x013)p=0;else if(id==0x18d)p=1;else continue;
  uint32_t owner=io->read(io->ctx,UINT64_C(0xc42d000)+4*i);
  if(owner==UINT32_MAX){h->code=Ace6ButtonsMapping;return 0;}
  if(!h->matches[p]++){h->apid[p]=i;h->owner[p]=owner;}
  if(!(owner&7)){h->preferred[p]++;h->apid[p]=i;h->owner[p]=owner;}
 }
 for(unsigned p=0;p<2;p++)if(h->preferred[p]>1||(!h->preferred[p]&&h->matches[p]!=1)){h->code=Ace6ButtonsMapping;return 0;}
 h->bound=1;h->phase=3;
 for(unsigned p=0;p<2;p++)if(!ace6_buttons_read(io,h,p,4,&h->type[p])||!ace6_buttons_read(io,h,p,5,&h->subtype[p]))goto transfer_failed;
 if(h->type[0]!=1||h->subtype[0]!=9||h->type[1]!=0x10||h->subtype[1]<0x10||h->subtype[1]>0x13){h->code=Ace6ButtonsIdentity;return 0;}
 h->phase=4;
 for(unsigned i=0;i<7;i++)if(!ace6_buttons_read(io,h,1,0x40+i,&h->gpio[i]))goto transfer_failed;
 if((h->gpio[0]&3)!=0||(h->gpio[1]&7)!=1||(h->gpio[2]&7)>3||(h->gpio[4]&15)!=0||!(h->gpio[6]&0x80)){h->code=Ace6ButtonsPinConfig;return 0;}
 unsigned mask;h->phase=5;if(!ace6_buttons_poll(io,h,&mask))goto transfer_failed;
 h->code=Ace6ButtonsReady;return 1;
transfer_failed:h->code=Ace6ButtonsTransfer;return 0;
}
struct ace6_button_key {uint8_t last,valid,stable,armed,down;};
struct ace6_button_filter {struct ace6_button_key keys[3];};
// Require two equal samples and a released state before believing a press.
static void ace6_buttons_sample(struct ace6_button_filter *f,unsigned raw,unsigned valid,unsigned *down,unsigned *up){
 *down=*up=0;
 for(unsigned i=0;i<3;i++){struct ace6_button_key *k=&f->keys[i];unsigned b=1U<<i;uint8_t p=(raw&b)!=0;
  if(!(valid&b)){k->valid=k->stable=0;continue;}
  if(!k->valid||k->last!=p){k->valid=1;k->last=p;k->stable=1;continue;}
  if(k->stable<2)k->stable++;
  if(!k->armed){if(!p)k->armed=1;continue;}
  if(k->down!=p){k->down=p;if(p)*down|=b;else *up|=b;}
 }
}
static unsigned ace6_buttons_release(struct ace6_button_filter *f){
 unsigned up=0;for(unsigned i=0;i<3;i++){if(f->keys[i].down)up|=1U<<i;f->keys[i]=(struct ace6_button_key){0};}return up;
}
#endif

// ---- XnuButtons.inc ----
// SPDX-License-Identifier: MIT
struct ab_map {uint64_t physical,size;vm_offset_t virtual_address;};
static struct ab_map ab_maps[]={{0xc400000,0x3000,0},{0xc42d000,0x1000,0},{0xc440000,0x8000,0}};
static LCK_GRP_DECLARE(ab_group,"ace6-buttons");
static LCK_MTX_DECLARE(ab_lock,&ab_group);
static uint32_t ab_stop_requested;static unsigned ab_ready,ab_samples,ab_errors,ab_fail_run,ab_down[3],ab_up[3];
static struct ace6_buttons_hw ab_hw;static struct ace6_button_filter ab_filter;
static boolean_t ab_irq_previous;
static struct ace6_screenshot_chord ab_screenshot;
static unsigned ab_held;
SYSCTL_DECL(_kern_hakios);
SYSCTL_UINT(_kern_hakios,OID_AUTO,ace6_buttons_ready,CTLFLAG_RD|CTLFLAG_LOCKED,&ab_ready,0,"Ace6 physical button reader ready");
SYSCTL_UINT(_kern_hakios,OID_AUTO,ace6_buttons_samples,CTLFLAG_RD|CTLFLAG_LOCKED,&ab_samples,0,"Ace6 button samples");
static vm_offset_t ab_address(uint64_t a){
 for(unsigned i=0;i<sizeof(ab_maps)/sizeof(ab_maps[0]);i++)if(a>=ab_maps[i].physical&&a-ab_maps[i].physical<=ab_maps[i].size-4)return ab_maps[i].virtual_address+(vm_offset_t)(a-ab_maps[i].physical);
 return 0;
}
static uint32_t ab_read(void *ctx,uint64_t a){
 (void)ctx;if(__atomic_load_n(&ab_stop_requested,__ATOMIC_ACQUIRE))return UINT32_MAX;
 vm_offset_t v=ab_address(a);if(!v)return UINT32_MAX;
 __asm__ volatile("dmb osh"::: "memory");uint32_t r=*(volatile uint32_t *)v;__asm__ volatile("dmb osh"::: "memory");return r;
}
static void ab_write(void *ctx,uint64_t a,uint32_t value){
 (void)ctx;if(__atomic_load_n(&ab_stop_requested,__ATOMIC_ACQUIRE))return;
 // Defense in depth: observer command only, never a PMIC-write opcode/data.
 if(a<0xc440000||a>=0xc448000||(a-0xc440000)%0x20||(value&0xf800000fU)!=(1U<<27))return;
 vm_offset_t v=ab_address(a);if(!v)return;
 __asm__ volatile("dmb osh"::: "memory");*(volatile uint32_t *)v=value;__asm__ volatile("dmb osh"::: "memory");
}
static void ab_delay(void *ctx,uint32_t us){(void)ctx;delay_for_interval(us,NSEC_PER_USEC);}
static int ab_begin(void *ctx){
 (void)ctx;ab_irq_previous=ml_set_interrupts_enabled(FALSE);hakios_spmi_lock();
 if(__atomic_load_n(&ab_stop_requested,__ATOMIC_ACQUIRE)){hakios_spmi_unlock();ml_set_interrupts_enabled(ab_irq_previous);return 0;}
 return 1;
}
static void ab_end(void *ctx){(void)ctx;hakios_spmi_unlock();ml_set_interrupts_enabled(ab_irq_previous);}
static struct ace6_buttons_io ab_io={NULL,ab_read,ab_write,ab_delay,ab_begin,ab_end};
static void ab_post(unsigned mask,int down){
 static const unsigned ids[]={HAKIOS_BUTTON_LOCK,HAKIOS_BUTTON_VOLUME_UP,HAKIOS_BUTTON_VOLUME_DOWN};
 for(unsigned i=0;i<3;i++)if(mask&(1U<<i)){
  if(down)ab_down[i]++;else ab_up[i]++;
  hakios_touch_post(down?HAKIOS_BUTTON_DOWN:HAKIOS_BUTTON_UP,ids[i],0,0);
  hakios_say("ace6-buttons: key=%u %s\n",ids[i],down?"down":"up");
 }
}
static void ab_cancel_keys(void)
{
    ace6_chord_cancel(&ab_screenshot, ab_post);
    ace6_buttons_release(&ab_filter);
    ab_held = 0;
}

void hakios_ace6_buttons_stop(void){
 __atomic_store_n(&ab_stop_requested,1,__ATOMIC_RELEASE);lck_mtx_lock(&ab_lock);
 ab_ready=0;ab_cancel_keys();lck_mtx_unlock(&ab_lock);
}
static bool ab_setup(void){
 for(unsigned i=0;i<sizeof(ab_maps)/sizeof(ab_maps[0]);i++){ab_maps[i].virtual_address=ml_io_map((vm_offset_t)ab_maps[i].physical,(vm_size_t)ab_maps[i].size);if(!ab_maps[i].virtual_address)return false;}
 bool ok=ace6_buttons_setup(&ab_io,&ab_hw)!=0;
 hakios_say("ace6-buttons: setup code=%u phase=%u arb=%x groups=%u pon=%u owner=%u matches=%u gpio=%u owner=%u matches=%u\n",
  ab_hw.code,ab_hw.phase,ab_hw.arb_id,ab_hw.groups,ab_hw.apid[0],ab_hw.owner[0],ab_hw.matches[0],ab_hw.apid[1],ab_hw.owner[1],ab_hw.matches[1]);
 hakios_say("ace6-buttons: type=%x/%x subtype=%x/%x GPIO40=%x %x %x %x %x %x %x status=%x pon=%x pin=%x\n",
  ab_hw.type[0],ab_hw.type[1],ab_hw.subtype[0],ab_hw.subtype[1],ab_hw.gpio[0],ab_hw.gpio[1],ab_hw.gpio[2],ab_hw.gpio[3],ab_hw.gpio[4],ab_hw.gpio[5],ab_hw.gpio[6],ab_hw.last_status,ab_hw.pon_status,ab_hw.gpio_status);
 if(ok){ab_ready=1;hakios_say("ACE6 XNU BUTTONS READY; power=PON7 volup=PON6 voldown=PM8550.GPIO6 read-only\n");}
 return ok;
}
static void ab_thread(__unused void *parameter,__unused wait_result_t result){
 lck_mtx_lock(&ab_lock);bool good=ab_setup();lck_mtx_unlock(&ab_lock);
 while(good&&!__atomic_load_n(&ab_stop_requested,__ATOMIC_ACQUIRE)){
  lck_mtx_lock(&ab_lock);
  if(!__atomic_load_n(&ab_stop_requested,__ATOMIC_ACQUIRE)){
   unsigned raw=0,down,up;int valid=ace6_buttons_poll(&ab_io,&ab_hw,&raw);ab_samples++;
   ace6_buttons_sample(&ab_filter,raw,valid?7:0,&down,&up);
   if (valid) {
       uint64_t ns;
       ab_fail_run = 0;
       ab_held = (ab_held | down) & ~up;
       absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
       if (ace6_chord_update(&ab_screenshot, ab_held, ns / NSEC_PER_MSEC, ab_post)) {
           hakios_touch_post(HAKIOS_BUTTON_DOWN, ACE6_BUTTON_SNAPSHOT, 0, 0);
           hakios_touch_post(HAKIOS_BUTTON_UP, ACE6_BUTTON_SNAPSHOT, 0, 0);
           hakios_say(ab_screenshot.pending & ACE6_KEY_VOLUME_UP ?
               "ace6-buttons: snapshot chord power+volume-up\n" :
               "ace6-buttons: snapshot chord power+volume-down\n");
       }
   }
   else {ab_errors++;if(++ab_fail_run>=3){ab_cancel_keys();ab_ready=0;good=false;hakios_say("ace6-buttons: stopped after repeated read failure status=%x\n",ab_hw.last_status);}}
  }
  lck_mtx_unlock(&ab_lock);
  if(!good)break;assert_wait_timeout((event_t)&ab_stop_requested,THREAD_UNINT,20,NSEC_PER_MSEC);thread_block(THREAD_CONTINUE_NULL);
 }
 thread_terminate(current_thread());
}
void hakios_ace6_buttons_init(void){
 uint32_t enabled=0;thread_t thread;PE_parse_boot_argn("buttons",&enabled,sizeof(enabled));
 if(!enabled)return;
 hakios_say("ace6-buttons: runtime worker enabled; kernel topology owns CPU count\n");
 if(kernel_thread_start(ab_thread,NULL,&thread)==KERN_SUCCESS)thread_deallocate(thread);
}
