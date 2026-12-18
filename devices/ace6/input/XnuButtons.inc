// SPDX-License-Identifier: MIT
struct ab_map {uint64_t physical,size;vm_offset_t virtual_address;};
static struct ab_map ab_maps[]={{0xc400000,0x3000,0},{0xc42d000,0x1000,0},{0xc440000,0x8000,0}};
static LCK_GRP_DECLARE(ab_group,"ace6-buttons");
static LCK_MTX_DECLARE(ab_lock,&ab_group);
static uint32_t ab_stop_requested;static unsigned ab_ready,ab_samples,ab_errors,ab_fail_run,ab_down[3],ab_up[3];
static struct ace6_buttons_hw ab_hw;static struct ace6_button_filter ab_filter;
static boolean_t ab_irq_previous;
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
  hakios_tl("ace6-buttons: key=%u %s\n",ids[i],down?"down":"up");
 }
}
void hakios_ace6_buttons_stop(void){
 __atomic_store_n(&ab_stop_requested,1,__ATOMIC_RELEASE);lck_mtx_lock(&ab_lock);
 ab_ready=0;ab_post(ace6_buttons_release(&ab_filter),0);lck_mtx_unlock(&ab_lock);
}
void hakios_ace6_buttons_quiesce(void){
 // No PMIC configuration or interrupt source was acquired; no cleanup MMIO.
 // Every observer transaction holds the common spinlock with IRQs masked.
 __atomic_store_n(&ab_stop_requested,1,__ATOMIC_RELEASE);ab_ready=0;
 hakios_tl("ace6-buttons: quiesced samples=%u errors=%u power=%u/%u volup=%u/%u voldown=%u/%u reads=%u failed=%u\n",
  ab_samples,ab_errors,ab_down[0],ab_up[0],ab_down[1],ab_up[1],ab_down[2],ab_up[2],ab_hw.reads,ab_hw.failed);
}
static bool ab_setup(void){
 for(unsigned i=0;i<sizeof(ab_maps)/sizeof(ab_maps[0]);i++){ab_maps[i].virtual_address=ml_io_map((vm_offset_t)ab_maps[i].physical,(vm_size_t)ab_maps[i].size);if(!ab_maps[i].virtual_address)return false;}
 bool ok=ace6_buttons_setup(&ab_io,&ab_hw)!=0;
 hakios_tl("ace6-buttons: setup code=%u phase=%u arb=%x groups=%u pon=%u owner=%u matches=%u gpio=%u owner=%u matches=%u\n",
  ab_hw.code,ab_hw.phase,ab_hw.arb_id,ab_hw.groups,ab_hw.apid[0],ab_hw.owner[0],ab_hw.matches[0],ab_hw.apid[1],ab_hw.owner[1],ab_hw.matches[1]);
 hakios_tl("ace6-buttons: type=%x/%x subtype=%x/%x GPIO40=%x %x %x %x %x %x %x status=%x pon=%x pin=%x\n",
  ab_hw.type[0],ab_hw.type[1],ab_hw.subtype[0],ab_hw.subtype[1],ab_hw.gpio[0],ab_hw.gpio[1],ab_hw.gpio[2],ab_hw.gpio[3],ab_hw.gpio[4],ab_hw.gpio[5],ab_hw.gpio[6],ab_hw.last_status,ab_hw.pon_status,ab_hw.gpio_status);
 if(ok){ab_ready=1;hakios_tl("ACE6 XNU BUTTONS READY; power=PON7 volup=PON6 voldown=PM8550.GPIO6 read-only\n");}
 return ok;
}
static void ab_thread(__unused void *parameter,__unused wait_result_t result){
 lck_mtx_lock(&ab_lock);bool good=ab_setup();lck_mtx_unlock(&ab_lock);
 while(good&&!__atomic_load_n(&ab_stop_requested,__ATOMIC_ACQUIRE)){
  lck_mtx_lock(&ab_lock);
  if(!__atomic_load_n(&ab_stop_requested,__ATOMIC_ACQUIRE)){
   unsigned raw=0,down,up;int valid=ace6_buttons_poll(&ab_io,&ab_hw,&raw);ab_samples++;
   ace6_buttons_sample(&ab_filter,raw,valid?7:0,&down,&up);
   if(valid){ab_fail_run=0;ab_post(down,1);ab_post(up,0);}
   else {ab_errors++;if(++ab_fail_run>=3){ab_post(ace6_buttons_release(&ab_filter),0);ab_ready=0;good=false;hakios_tl("ace6-buttons: stopped after repeated read failure status=%x\n",ab_hw.last_status);}}
  }
  lck_mtx_unlock(&ab_lock);
  if(!good)break;assert_wait_timeout((event_t)&ab_stop_requested,THREAD_UNINT,20,NSEC_PER_MSEC);thread_block(THREAD_CONTINUE_NULL);
 }
 thread_terminate(current_thread());
}
void hakios_ace6_buttons_init(void){
 uint32_t enabled=1;thread_t thread;PE_parse_boot_argn("buttons",&enabled,sizeof(enabled));
 if(!enabled)return;
 hakios_tl("ace6-buttons: runtime worker enabled; kernel topology owns CPU count\n");
 if(kernel_thread_start(ab_thread,NULL,&thread)==KERN_SUCCESS)thread_deallocate(thread);
}
