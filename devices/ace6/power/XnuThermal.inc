// SPDX-License-Identifier: MIT
// Ace6-only TSENS observation. No write API, interrupts, trip policy or calibration.
static vm_offset_t ar_tm[4],ar_srot[4];static unsigned ar_enabled,ar_polls;
static uint64_t ar_last_ms;static struct at_snapshot ar_snapshot;
static int ar_max_mc=-273000,ar_valid;
SYSCTL_INT(_kern_hakios,OID_AUTO,thermal_max_mc,CTLFLAG_RD|CTLFLAG_LOCKED,&ar_max_mc,0,"Ace6 current hottest valid TSENS reading; -273000 if unavailable");
SYSCTL_INT(_kern_hakios,OID_AUTO,thermal_valid_sensors,CTLFLAG_RD|CTLFLAG_LOCKED,&ar_valid,0,"Ace6 valid TSENS channels in current snapshot");
SYSCTL_UINT(_kern_hakios,OID_AUTO,thermal_polls,CTLFLAG_RD|CTLFLAG_LOCKED,&ar_polls,0,"Ace6 read-only thermal snapshots");
static uint32_t ar_read(void *ctx,uint64_t a){
 (void)ctx;if(!xu_io_allowed())return UINT32_MAX;
 for(unsigned b=0;b<4;b++){
  vm_offset_t v=0;
  if(ar_srot[b]&&(a==at_layout[b].srot||a==at_layout[b].srot+4))v=ar_srot[b]+(vm_offset_t)(a-at_layout[b].srot);
  else if(ar_tm[b]&&(a==at_layout[b].tm+0xe4||(a>=at_layout[b].tm+0xa0&&a<at_layout[b].tm+0xa0+4*at_layout[b].count&&!(a&3))))v=ar_tm[b]+(vm_offset_t)(a-at_layout[b].tm);
  if(v){xu_fence();uint32_t r=*(volatile uint32_t *)v;xu_fence();return r;}
 }return UINT32_MAX;
}
static struct at_io ar_io={NULL,ar_read};
static void ar_init(void){
 uint32_t enabled=0;PE_parse_boot_argn("ace6_thermal",&enabled,sizeof(enabled));if(enabled!=1)return;
 for(unsigned b=0;b<4;b++){
  ar_srot[b]=ml_io_map_unmappable((vm_offset_t)at_layout[b].srot,0x1000,VM_WIMG_IO);
  ar_tm[b]=ml_io_map_unmappable((vm_offset_t)at_layout[b].tm,0x1000,VM_WIMG_IO);
  if(!ar_srot[b]||!ar_tm[b])return;
 }ar_enabled=1;ar_snapshot.maximum=INT32_MIN;ar_snapshot.hottest=UINT32_MAX;
}
static void ar_poll(void){
 if(!ar_enabled)return;uint64_t now=xu_uptime_ms();if(now-ar_last_ms<2000)return;ar_last_ms=now;
 at_scan(&ar_io,&ar_snapshot);ar_polls++;ar_valid=(int)ar_snapshot.valid;ar_max_mc=ar_valid?ar_snapshot.maximum:-273000;
 if(ar_polls<=2){
  hakios_tl("ace6-thermal: poll=%u valid=%u blocks=%x max_mc=%d hottest=%u\n",ar_polls,ar_snapshot.valid,ar_snapshot.block_mask,ar_max_mc,ar_snapshot.hottest);
  for(unsigned b=0;b<4;b++)hakios_tl("ace6-thermal: b=%u ver=%x ctrl=%x ready=%x mask=%x max_mc=%d errors=%u\n",b,ar_snapshot.blocks[b].version,ar_snapshot.blocks[b].control,ar_snapshot.blocks[b].ready,ar_snapshot.blocks[b].valid_mask,ar_snapshot.blocks[b].maximum,ar_snapshot.blocks[b].errors);
 }
}
static int xu_thermal_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes){
 if(!ar_enabled||bytes<56)return 0;int n;
 if(AsciiStrCmp(name,"thermal-state")==0)n=snprintf(out,bytes,"n=%x g=%x b=%x t=%x h=%x",ar_polls,ar_snapshot.valid,ar_snapshot.block_mask,(unsigned)ar_snapshot.maximum,ar_snapshot.hottest);
 else if(AsciiStrCmp(name,"thermal-top")==0){if(ar_snapshot.hottest>=AT_SENSOR_COUNT)return 0;n=snprintf(out,bytes,"%s %dmC",at_sensors[ar_snapshot.hottest].name,ar_snapshot.maximum);}
 else{unsigned b=(unsigned)(name[9]-'0');if(b>=4)return 0;const struct at_block *v=&ar_snapshot.blocks[b];n=snprintf(out,bytes,"v=%x c=%x r=%x m=%x t=%x",v->version,v->control,v->ready,v->valid_mask,(unsigned)v->maximum);}
 return n>=0&&(UINTN)n<bytes;
}
