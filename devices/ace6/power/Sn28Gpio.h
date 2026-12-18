// SPDX-License-Identifier: MIT
// Runtime FDT: SN28Z729, GPIO66 SDA / GPIO67 SCL. Open-drain via output-enable;
// the only driven level is zero. Original mux/latches are restored every sample.
#ifndef ACE6_SN28_GPIO_H
#define ACE6_SN28_GPIO_H
#include <stdint.h>
struct xg_gpio_io {void *ctx;uint32_t (*read)(void *,uint64_t);int (*write)(void *,uint64_t,uint32_t);};
struct xg_gpio {uint32_t cfg[2],out[2],owned,restored;};
static uint64_t xg_pin(unsigned pin){return UINT64_C(0xf142000)+0x1000*pin;}
static int xg_cfg(struct xg_gpio_io *io,unsigned pin,uint32_t value){
 return io->write(io->ctx,xg_pin(pin),value)&&io->read(io->ctx,xg_pin(pin))==value;
}
static int xg_gpio_restore(struct xg_gpio_io *io,struct xg_gpio *g){
 if(!g->owned)return g->restored!=0;int ok=1;
 for(unsigned p=0;p<2;p++)ok=xg_cfg(io,p,g->cfg[p]&~0x23cU)&&ok;
 for(unsigned p=0;p<2;p++)ok=io->write(io->ctx,xg_pin(p)+4,g->out[p]&2)&&ok;
 for(unsigned p=0;p<2;p++){
  ok=xg_cfg(io,p,g->cfg[p])&&ok;
  ok=(((io->read(io->ctx,xg_pin(p)+4)^g->out[p])&2)==0)&&ok;
 }
 g->restored=ok;if(ok)g->owned=0;return ok;
}
static enum xg_result xg_gpio_begin(struct xg_gpio_io *io,struct xg_gpio *g){
 *g=(struct xg_gpio){0};
 for(unsigned p=0;p<2;p++){
  g->cfg[p]=io->read(io->ctx,xg_pin(p));g->out[p]=io->read(io->ctx,xg_pin(p)+4);
  if(g->cfg[p]==UINT32_MAX||g->out[p]==UINT32_MAX)return XgIo;
  unsigned mux=(g->cfg[p]>>2)&15;
  if((g->cfg[p]&0x1800)||mux>1||(!mux&&(g->cfg[p]&0x200)))return XgConfig;
 }
 g->owned=1;
 for(unsigned p=0;p<2;p++)if(!xg_cfg(io,p,g->cfg[p]&~0x23cU)||!io->write(io->ctx,xg_pin(p)+4,0))return XgIo;
 return XgOk;
}
static int xg_gpio_low(struct xg_gpio_io *io,struct xg_gpio *g,unsigned pin,unsigned low){
 if(pin>1||!g->owned)return 0;
 return xg_cfg(io,pin,(g->cfg[pin]&~0x23cU)|(low?0x200U:0));
}
static int xg_gpio_sample(struct xg_gpio_io *io,unsigned pin){
 if(pin>1)return -1;uint32_t v=io->read(io->ctx,xg_pin(pin)+4);return v==UINT32_MAX?-1:(int)(v&1);
}
#endif
