// SPDX-License-Identifier: MIT
// Measured raw readback and native power-source publication, no charger control.
static vm_offset_t xg_va[2];static struct xg_gpio xg_gpio_state;
static struct xg_raw xg_last;static unsigned xg_code=XgConfig,xg_good,xg_errors,xg_reg,xg_enabled;
static uint64_t xg_last_ms;
static unsigned xg_published,xg_publish_failed;
#ifdef HAKIOS_ACE6_POWER_SOURCE
extern int Ace6PowerReport(const void *,unsigned);
extern int Ace6PowerInfo(unsigned *,unsigned *,unsigned *);
#endif
static uint32_t xg_mmio_read(void *ctx,uint64_t a){
 (void)ctx;if(!xu_io_allowed())return UINT32_MAX;
 for(unsigned p=0;p<2;p++)if(xg_va[p]&&(a==xg_pin(p)||a==xg_pin(p)+4)){
  xu_fence();uint32_t v=*(volatile uint32_t *)(xg_va[p]+(vm_offset_t)(a-xg_pin(p)));xu_fence();return v;
 }return UINT32_MAX;
}
static int xg_mmio_write(void *ctx,uint64_t a,uint32_t value){
 (void)ctx;if(!xu_io_allowed())return 0;
 for(unsigned p=0;p<2;p++)if(xg_va[p]&&(a==xg_pin(p)||a==xg_pin(p)+4)){
  if(a==xg_pin(p)+4&&(value&~2U))return 0;
  xu_fence();*(volatile uint32_t *)(xg_va[p]+(vm_offset_t)(a-xg_pin(p)))=value;xu_fence();return 1;
 }return 0;
}
static struct xg_gpio_io xg_gpio_io={NULL,xg_mmio_read,xg_mmio_write};
static int xg_line_low(void *ctx,unsigned pin,unsigned low){(void)ctx;return xg_gpio_low(&xg_gpio_io,&xg_gpio_state,pin,low);}
static int xg_line_sample(void *ctx,unsigned pin){(void)ctx;return xg_gpio_sample(&xg_gpio_io,pin);}
static void xg_delay(void *ctx,unsigned us){(void)ctx;delay_for_interval(us,NSEC_PER_USEC);}
static struct xg_bus xg_bus={NULL,xg_line_low,xg_line_sample,xg_delay};
static void xg_restore(void){if(xg_gpio_state.owned&&!xg_gpio_restore(&xg_gpio_io,&xg_gpio_state))xg_code=XgRestore;}
static void xg_init(void){
 uint32_t enabled=0;PE_parse_boot_argn("ace6_gauge",&enabled,sizeof(enabled));if(enabled!=1)return;
 for(unsigned p=0;p<2;p++){
  xg_va[p]=ml_io_map_unmappable((vm_offset_t)xg_pin(p),0x1000,VM_WIMG_IO);
  if(!xg_va[p]){xg_code=XgIo;return;}
 }xg_enabled=1;
}
static void xg_poll(void){
 if(!xg_enabled||xg_code==XgRestore||(!xg_good&&xg_errors>=3))return;
 uint64_t now=xu_uptime_ms();if(now-xg_last_ms<5000)return;xg_last_ms=now;
 struct xg_raw raw={0};uint16_t values[5]={0};static const unsigned regs[]={6,8,10,12,44};
 xg_code=xg_gpio_begin(&xg_gpio_io,&xg_gpio_state);
 if(!xg_code)for(unsigned i=0;i<5;i++){xg_reg=regs[i];xg_code=xg_read_word(&xg_bus,regs[i],&values[i]);if(xg_code)break;}
 raw=(struct xg_raw){values[0],values[1],values[2],values[3],values[4]};
 xg_restore();if(!xg_code&&!xg_raw_valid(&raw))xg_code=XgData;
 if(xg_code)xg_errors++;else{
  xg_last=raw;xg_good++;
#ifdef HAKIOS_ACE6_POWER_SOURCE
  struct ace6_power_sample sample={sizeof(sample),xg_good,raw.temperature,raw.voltage,raw.current,raw.flags,raw.soc,0};
  if(Ace6PowerReport(&sample,sizeof(sample)))xg_published++;else xg_publish_failed++;
#endif
 }
 if(xg_good+xg_errors<=4)hakios_tl("ace6-gauge: status=%u good=%u errors=%u reg=%x restored=%u T=%x V=%x I=%x F=%x SOC=%x cfg=%x/%x\n",
  xg_code,xg_good,xg_errors,xg_reg,xg_gpio_state.restored,raw.temperature,raw.voltage,raw.current,raw.flags,raw.soc,xg_gpio_state.cfg[0],xg_gpio_state.cfg[1]);
}
static int xu_battery_getvar(const CHAR8 *name,CHAR8 *out,UINTN bytes){
 int n;if(bytes<56)return 0;
 if(AsciiStrCmp(name,"battery-source")==0){
  unsigned percent=0,maximum=0,sequence=0,ok=0;
#ifdef HAKIOS_ACE6_POWER_SOURCE
  ok=Ace6PowerInfo(&percent,&maximum,&sequence);
#endif
  n=snprintf(out,bytes,"s=%x p=%x m=%x n=%x",ok,percent,maximum,sequence);
 }
 else if(AsciiStrCmp(name,"battery-state")==0)n=snprintf(out,bytes,"s=%x n=%x e=%x r=%x g=%x",xg_code,xg_good,xg_errors,xg_reg,xg_gpio_state.restored);
 else if(AsciiStrCmp(name,"battery-gpio")==0)n=snprintf(out,bytes,"a=%x b=%x x=%x y=%x",xg_gpio_state.cfg[0],xg_gpio_state.cfg[1],xg_gpio_state.out[0],xg_gpio_state.out[1]);
 else if(xg_good)n=snprintf(out,bytes,"t=%x v=%x i=%x f=%x p=%x",xg_last.temperature,xg_last.voltage,xg_last.current,xg_last.flags,xg_last.soc);
 else return 0;
 return n>=0&&(UINTN)n<bytes;
}
