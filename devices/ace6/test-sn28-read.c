// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "power/Sn28Read.h"
#include "power/Sn28Gpio.h"
struct wire {unsigned low[2],bits[80],n,at,edges[80],edge_n,calls,delays,stretch,stuck;};
static int low(void *ctx,unsigned pin,unsigned down){
 struct wire *w=ctx;assert(pin<2&&down<2);w->calls++;
 if(pin==XgScl&&w->low[pin]&&!down){assert(w->edge_n<80);w->edges[w->edge_n++]=!w->low[XgSda];}
 w->low[pin]=down;return 1;
}
static int sample(void *ctx,unsigned pin){
 struct wire *w=ctx;assert(pin<2&&!w->low[pin]);
 if(pin==XgScl){if(w->stuck)return 0;if(w->stretch){w->stretch--;return 0;}return 1;}
 assert(w->at<w->n);return (int)w->bits[w->at++];
}
static void delay_us(void *ctx,unsigned us){struct wire *w=ctx;assert(us>0&&us<=5);w->delays+=us;}
static void push(struct wire *w,unsigned bit){assert(w->n<80);w->bits[w->n++]=bit;}
static void send_bits(struct wire *w,unsigned byte){for(int bit=7;bit>=0;bit--)if(byte&(1U<<bit))push(w,1);push(w,0);}
static void prepare(struct wire *w,unsigned reg,unsigned value){
 *w=(struct wire){0};push(w,1);send_bits(w,0xaa);send_bits(w,reg);push(w,1);send_bits(w,0xab);
 for(unsigned byte=0;byte<2;byte++)for(int bit=7;bit>=0;bit--)push(w,(value>>(8*byte+bit))&1);push(w,1);
}
static unsigned byte_at(struct wire *w,unsigned offset){unsigned v=0;for(unsigned i=0;i<8;i++)v=(v<<1)|w->edges[offset+i];return v;}
struct gpio_model {uint32_t cfg[2],data[2];unsigned writes,fail_at;};
static unsigned pin_at(uint64_t a){assert(a==xg_pin(0)||a==xg_pin(0)+4||a==xg_pin(1)||a==xg_pin(1)+4);return (unsigned)((a-xg_pin(0))/0x1000);}
static uint32_t read_reg(void *ctx,uint64_t a){struct gpio_model *m=ctx;unsigned p=pin_at(a);return (a&4)?m->data[p]:m->cfg[p];}
static int write_reg(void *ctx,uint64_t a,uint32_t v){
 struct gpio_model *m=ctx;unsigned p=pin_at(a);m->writes++;if(m->fail_at==m->writes)return 0;
 if(a&4){assert(!(v&~2U));assert(!(v&2)||!(m->cfg[p]&0x200)||((m->cfg[p]>>2)&15));m->data[p]=(m->data[p]&1)|(v&2);}
 else m->cfg[p]=v;return 1;
}
int main(void){unsigned cases=0;
#define CHECK(c) do{assert(c);cases++;}while(0)
 struct wire w;struct xg_bus bus={&w,low,sample,delay_us};uint16_t value;
 const unsigned regs[]={6,8,10,12,44};
 for(unsigned i=0;i<5;i++){
  prepare(&w,regs[i],0xa652);value=0;CHECK(xg_read_word(&bus,regs[i],&value)==XgOk&&value==0xa652);
  CHECK(w.at==w.n&&w.edge_n==47);CHECK(byte_at(&w,0)==0xaa&&byte_at(&w,9)==regs[i]&&byte_at(&w,19)==0xab);
  CHECK(w.edges[36]==0&&w.edges[45]==1);CHECK(!w.low[0]&&!w.low[1]);
 }
 for(unsigned reg=0;reg<256;reg++)if(!xg_register_allowed(reg)){
  memset(&w,0,sizeof(w));value=0xbeef;CHECK(xg_read_word(&bus,reg,&value)==XgRegister&&value==0xbeef&&w.calls==0);
 }
 prepare(&w,6,3100);w.bits[0]=0;value=0xbeef;CHECK(xg_read_word(&bus,6,&value)==XgBusy&&value==0xbeef);
 prepare(&w,6,3100);w.bits[1]=0;value=0xbeef;CHECK(xg_read_word(&bus,6,&value)==XgArbitration&&value==0xbeef&&w.edge_n==1);
 prepare(&w,6,3100);w.bits[5]=1;w.bits[6]=1;w.n=7;value=0xbeef;CHECK(xg_read_word(&bus,6,&value)==XgNack&&value==0xbeef);
 prepare(&w,6,3100);w.stretch=3;CHECK(xg_read_word(&bus,6,&value)==XgOk&&value==3100);
 prepare(&w,6,3100);w.stuck=1;CHECK(xg_read_word(&bus,6,&value)==XgClock&&w.delays==1000);
 struct xg_raw raw={.temperature=3100,.voltage=7700,.soc=50};CHECK(xg_raw_valid(&raw));
 raw.temperature=0;CHECK(!xg_raw_valid(&raw));raw.temperature=3100;raw.voltage=3850;CHECK(!xg_raw_valid(&raw));
 raw.voltage=7700;raw.soc=101;CHECK(!xg_raw_valid(&raw));
 struct gpio_model m={.cfg={0x84,0x84},.data={3,3}};struct xg_gpio_io io={&m,read_reg,write_reg};struct xg_gpio g;
 CHECK(xg_gpio_begin(&io,&g)==XgOk&&g.owned&&!g.restored);
 CHECK(!(m.cfg[0]&0x23c)&&!(m.cfg[1]&0x23c)&&m.data[0]==1&&m.data[1]==1);
 CHECK(xg_gpio_low(&io,&g,0,1)&&(m.cfg[0]&0x200));CHECK(xg_gpio_low(&io,&g,0,0)&&!(m.cfg[0]&0x200));
 CHECK(xg_gpio_restore(&io,&g)&&!g.owned&&g.restored&&m.cfg[0]==0x84&&m.cfg[1]==0x84&&m.data[0]==3&&m.data[1]==3);
 for(unsigned bad=0;bad<4;bad++){
  m=(struct gpio_model){.cfg={bad==0?UINT32_MAX:bad==1?0x88:bad==2?0x280:0x884,0x84},.data={3,3}};
  CHECK(xg_gpio_begin(&io,&g)!=XgOk&&m.writes==0&&!g.owned);
 }
 m=(struct gpio_model){.cfg={0x84,0x84},.data={3,3},.fail_at=3};CHECK(xg_gpio_begin(&io,&g)==XgIo&&g.owned);
 CHECK(xg_gpio_restore(&io,&g)&&g.restored&&m.cfg[0]==0x84&&m.cfg[1]==0x84&&m.data[0]==3&&m.data[1]==3);
 printf("SN28 read-only: %u fixed-address/allowlist/waveform/arbitration/stretch/GPIO-restore cases PASS.\n",cases);return 0;
}
