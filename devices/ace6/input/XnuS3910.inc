// SPDX-License-Identifier: MIT
// Compiled only by the Ace6 driver manifest; shared protocol/MMIO primitives
// are embedded by make-xnu-touch.py so generic XNU sync needs only this .c file.
struct ace6_map {uint64_t physical,size;vm_offset_t virtual_address;};
static struct ace6_map ace6_maps[]={
  {0x100000,0x1f5000,0},{0xa90000,0x4000,0},{0xf100000,0x100000,0},
  {0xc400000,0x3000,0},{0xc42d000,0x1000,0},{0xc440000,0x8000,0},
  {0xc500000,0x400000,0},{0x16520000,0x10000,0},{0x81c60000,0x20000,0}
};
static LCK_GRP_DECLARE(ace6_touch_group,"ace6-s3910");
static LCK_MTX_DECLARE(ace6_touch_lock,&ace6_touch_group);
static uint32_t ace6_stop_requested,ace6_cleanup_io,ace6_mapped,ace6_session;
static unsigned ace6_ready,ace6_frames,ace6_bad,ace6_down,ace6_moves,ace6_up;
static struct ace6_touch_diagnostics ace6_diag;
static struct ace6_touch_identify ace6_id;
static struct ace6_tcm_info ace6_info;
static struct ace6_tcm_point ace6_points[10];
static struct ace6_tcm_packet ace6_packet;
static uint8_t ace6_config[ACE6_TCM_MAX];
SYSCTL_DECL(_kern_hakios);
SYSCTL_UINT(_kern_hakios,OID_AUTO,ace6_touch_ready,CTLFLAG_RD|CTLFLAG_LOCKED,&ace6_ready,0,"Ace6 touch session ready");
SYSCTL_UINT(_kern_hakios,OID_AUTO,ace6_touch_frames,CTLFLAG_RD|CTLFLAG_LOCKED,&ace6_frames,0,"Ace6 decoded report frames");
SYSCTL_UINT(_kern_hakios,OID_AUTO,ace6_touch_bad,CTLFLAG_RD|CTLFLAG_LOCKED,&ace6_bad,0,"Ace6 rejected report frames");
static int ace6_io_allowed(void) {
  return !__atomic_load_n(&ace6_stop_requested,__ATOMIC_ACQUIRE)||
    __atomic_load_n(&ace6_cleanup_io,__ATOMIC_ACQUIRE);
}
static vm_offset_t ace6_address(uint64_t physical) {
  for(unsigned i=0;i<sizeof(ace6_maps)/sizeof(ace6_maps[0]);i++) {
    struct ace6_map *m=&ace6_maps[i];
    if(physical>=m->physical&&physical-m->physical<=m->size-4)
      return m->virtual_address+(vm_offset_t)(physical-m->physical);
  }
  return 0;
}
static uint32_t ace6_read(void *ctx,uint64_t physical) {
  (void)ctx;if(!ace6_io_allowed())return UINT32_MAX;
  vm_offset_t a=ace6_address(physical);if(!a)return UINT32_MAX;
  __asm__ volatile("dmb osh" ::: "memory");uint32_t v=*(volatile uint32_t *)a;
  __asm__ volatile("dmb osh" ::: "memory");return v;
}
static void ace6_write(void *ctx,uint64_t physical,uint32_t v) {
  (void)ctx;if(!ace6_io_allowed())return;
  vm_offset_t a=ace6_address(physical);if(!a)return;
  __asm__ volatile("dmb osh" ::: "memory");*(volatile uint32_t *)a=v;
  __asm__ volatile("dmb osh" ::: "memory");
}
static void ace6_delay(void *ctx,uint32_t us) {(void)ctx;delay_for_interval(us,NSEC_PER_USEC);}
static struct ace6_touch_clock_io ace6_io={NULL,ace6_read,ace6_write,ace6_delay};
static int ace6_transfer(void *ctx,const uint8_t *tx,uint8_t *rx,size_t n) {
  (void)ctx;return ace6_io_allowed()&&ati_wire(&ace6_io,tx,rx,n);
}
static struct ace6_tcm_bus ace6_bus={NULL,ace6_transfer,ace6_delay};
static void ace6_release_points(void) {
  for(unsigned i=0;i<10;i++)if(ace6_points[i].active) {
    hakios_touch_post(HAKIOS_TOUCH_UP,i,ace6_points[i].x*65535u/ace6_info.x,
      ace6_points[i].y*65535u/ace6_info.y);ace6_points[i].active=0;ace6_up++;
  }
}
static void ace6_cleanup(void) {
  __atomic_store_n(&ace6_cleanup_io,1,__ATOMIC_RELEASE);ace6_ready=0;
  if(__atomic_exchange_n(&ace6_session,0,__ATOMIC_ACQ_REL))ace6_touch_identify_stop(&ace6_io,&ace6_id);
  __atomic_store_n(&ace6_cleanup_io,0,__ATOMIC_RELEASE);
}
void hakios_ace6_s3910_stop(void) {
  // Finish an already locked bus transaction before denying further IO.
  lck_mtx_lock(&ace6_touch_lock);
  __atomic_store_n(&ace6_stop_requested,1,__ATOMIC_RELEASE);
  ace6_release_points();ace6_cleanup();
  lck_mtx_unlock(&ace6_touch_lock);
}
// Invoked under the USB mutex: never wait for touch, and never access hardware.
int hakios_ace6_s3910_diagnostics(unsigned selector,char *out,unsigned bytes) {
  if(selector>2||bytes<56||!out||!lck_mtx_try_lock(&ace6_touch_lock))return 0;
  ace6_diag.frames=ace6_frames;ace6_diag.bad=ace6_bad;
  int ok=ace6_touch_format(selector,&ace6_diag,out,bytes);
  lck_mtx_unlock(&ace6_touch_lock);return ok;
}
// A single-core return/panic may interrupt the polling thread mid-SPI. Mask
// IRQs while deasserting CS/reset and restoring the owned session; after that
// all resumed worker IO is denied. No sleeping mutex is taken on this path.
void hakios_ace6_s3910_quiesce(void) {
  __atomic_store_n(&ace6_stop_requested,1,__ATOMIC_RELEASE);
  if(!__atomic_load_n(&ace6_mapped,__ATOMIC_ACQUIRE))return;
  boolean_t old=ml_set_interrupts_enabled(FALSE);
  if(__atomic_load_n(&ace6_session,__ATOMIC_ACQUIRE))ace6_cleanup();
  else if(ace6_id.gpio_saved&&ace6_id.phase>=5) {
    __atomic_store_n(&ace6_cleanup_io,1,__ATOMIC_RELEASE);
    ati_output(&ace6_io,51,1);ati_output(&ace6_io,161,0);
    __atomic_store_n(&ace6_cleanup_io,0,__ATOMIC_RELEASE);
  }
  ml_set_interrupts_enabled(old);
  hakios_tl("ace6-touch: quiesced frames=%u bad=%u down=%u move=%u up=%u gpio=%u avdd=%u rsc=%u\n",
    ace6_frames,ace6_bad,ace6_down,ace6_moves,ace6_up,
    ace6_id.gpio_restored,ace6_id.power.avdd_restored,ace6_id.power.rsc_restored);
  hakios_tl("ace6-touch: faults read=%u decode=%u stop=%u last_read=%u last_decode=%u index=%u code=%x bytes=%u\n",
    ace6_diag.read_bad,ace6_diag.decode_bad,ace6_diag.stop_bad,ace6_diag.last_read,
    ace6_diag.last_decode,ace6_diag.index,ace6_diag.code,ace6_diag.bytes);
  hakios_tl("ace6-touch: wire h=%02x%02x%02x%02x p=%02x%02x t=%02x valid=%u\n",
    ace6_diag.wire.header[0],ace6_diag.wire.header[1],ace6_diag.wire.header[2],ace6_diag.wire.header[3],
    ace6_diag.wire.prefix[0],ace6_diag.wire.prefix[1],ace6_diag.wire.padding,ace6_diag.wire.valid);
}
static bool ace6_cmd(uint8_t code,const uint8_t *p,unsigned n) {
  return ace6_tcm_command(&ace6_bus,code,p,n,&ace6_packet)!=0;
}
static bool ace6_setup(void) {
  for(unsigned i=0;i<sizeof(ace6_maps)/sizeof(ace6_maps[0]);i++) {
    ace6_maps[i].virtual_address=ml_io_map((vm_offset_t)ace6_maps[i].physical,(vm_size_t)ace6_maps[i].size);
    if(!ace6_maps[i].virtual_address)return false;
  }
  __atomic_store_n(&ace6_mapped,1,__ATOMIC_RELEASE);
  if(!ace6_touch_identify_start(&ace6_io,&ace6_id)) {
    hakios_tl("ace6-touch: init blocked phase=%u power=%u protocol=%u clock=%s\n",
      ace6_id.phase,ace6_id.power.code,ace6_id.protocol,ace6_touch_clock_name(ace6_id.clock.code));
    return false;
  }
  __atomic_store_n(&ace6_session,1,__ATOMIC_RELEASE);
  uint8_t report=0x11,lbp[]={0x11,2,0},doze[]={1,1,0};
  if(!ace6_cmd(6,&report,1))return false;
  bool got=false;
  for(unsigned i=0;i<5;i++) {
    if(!ace6_cmd(0x20,NULL,0))return false;
    if(ace6_tcm_app_info(&ace6_packet,&ace6_info)){got=true;break;}
    ace6_delay(NULL,50000);
  }
  if(!got||!ace6_cmd(0x24,lbp,3)||!ace6_cmd(0x24,doze,3))return false;
  bzero(ace6_config,sizeof(ace6_config));memcpy(ace6_config,ace6_tcm_layout,sizeof(ace6_tcm_layout));
  if(!ace6_cmd(0x26,ace6_config,ace6_info.config_bytes)||!ace6_cmd(0x25,NULL,0)||
     ace6_packet.n<sizeof(ace6_tcm_layout)||memcmp(ace6_packet.data,ace6_tcm_layout,sizeof(ace6_tcm_layout))||
     !ace6_cmd(5,&report,1))return false;
  ace6_ready=1;
  hakios_tl("ACE6 XNU TOUCH READY; part=%s raw=%ux%u slots=%u mode=software-SPI\n",
    ace6_id.identity.part,ace6_info.x,ace6_info.y,ace6_info.slots);
  return true;
}
static void ace6_poll(void) {
  if(ace6_read(NULL,ati_pin(162)+4)&1)return;
  struct ace6_tcm_wire wire;
  unsigned reason=ace6_tcm_read_detailed(&ace6_bus,&ace6_packet,&wire),index=0xff;
  if(reason){
    ace6_bad++;ace6_diag.read_bad++;ace6_diag.last_read=reason;
    ace6_diag.index=0xff;ace6_diag.code=ace6_packet.code;ace6_diag.bytes=wire.bytes;ace6_diag.wire=wire;
    unsigned stopped=__atomic_load_n(&ace6_stop_requested,__ATOMIC_ACQUIRE)!=0;
    ace6_diag.stop_bad+=stopped;
    if(ace6_bad<=8)hakios_tl("ace6-touch: reject read=%u stop=%u h=%02x%02x%02x%02x p=%02x%02x t=%02x valid=%u\n",
      reason,stopped,wire.header[0],wire.header[1],wire.header[2],wire.header[3],wire.prefix[0],wire.prefix[1],wire.padding,wire.valid);
    ace6_release_points();return;
  }
  if(ace6_packet.code!=0x11)return;
  struct ace6_tcm_point points[10];
  reason=ace6_tcm_decode_detailed(&ace6_packet,&ace6_info,points,&index);
  if(reason){
    ace6_bad++;ace6_diag.decode_bad++;ace6_diag.last_decode=reason;
    ace6_diag.index=index;ace6_diag.code=ace6_packet.code;ace6_diag.bytes=ace6_packet.n;ace6_diag.wire=wire;
    unsigned stopped=__atomic_load_n(&ace6_stop_requested,__ATOMIC_ACQUIRE)!=0;ace6_diag.stop_bad+=stopped;
    if(ace6_bad<=8)hakios_tl("ace6-touch: reject decode=%u index=%u stop=%u code=%x bytes=%u\n",
      reason,index,stopped,ace6_packet.code,ace6_packet.n);
    return;
  }
  ace6_frames++;
  for(unsigned i=0;i<10;i++) {
    if(points[i].active) {
      unsigned x=points[i].x*65535u/ace6_info.x,y=points[i].y*65535u/ace6_info.y;
      if(!ace6_points[i].active){ace6_down++;hakios_touch_post(HAKIOS_TOUCH_DOWN,i,x,y);}
      else if(points[i].x!=ace6_points[i].x||points[i].y!=ace6_points[i].y) {
        ace6_moves++;hakios_touch_post(HAKIOS_TOUCH_MOVE,i,x,y);
      }
    }else if(ace6_points[i].active) {
      ace6_up++;hakios_touch_post(HAKIOS_TOUCH_UP,i,ace6_points[i].x*65535u/ace6_info.x,
        ace6_points[i].y*65535u/ace6_info.y);
    }
    ace6_points[i]=points[i];
  }
}
static void ace6_thread(__unused void *parameter,__unused wait_result_t result) {
  lck_mtx_lock(&ace6_touch_lock);
  bool good=ace6_setup();
  if(!good){hakios_tl("ace6-touch: setup failed code=%x bytes=%u\n",ace6_packet.code,ace6_packet.n);ace6_cleanup();}
  lck_mtx_unlock(&ace6_touch_lock);
  while(good&&!__atomic_load_n(&ace6_stop_requested,__ATOMIC_ACQUIRE)) {
    lck_mtx_lock(&ace6_touch_lock);
    if(!__atomic_load_n(&ace6_stop_requested,__ATOMIC_ACQUIRE))ace6_poll();
    lck_mtx_unlock(&ace6_touch_lock);
    // Sleep rather than busy-wait between looks, leaving the single boot CPU
    // available for launchd/backboardd/software composition.
    assert_wait_timeout((event_t)&ace6_stop_requested,THREAD_UNINT,20,NSEC_PER_MSEC);
    thread_block(THREAD_CONTINUE_NULL);
  }
  thread_terminate(current_thread());
}
void hakios_ace6_s3910_init(void) {
  uint32_t enabled=1;thread_t thread;
  PE_parse_boot_argn("touchscreen",&enabled,sizeof(enabled));
  if(!enabled)return;
  hakios_tl("ace6-touch: runtime worker enabled; kernel topology owns CPU count\n");
  if(kernel_thread_start(ace6_thread,NULL,&thread)==KERN_SUCCESS)thread_deallocate(thread);
}
