// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "power/Sn28Read.h"
#include "power/Sn28Gpio.h"
struct wire {
 unsigned low[2], bits[512], n, at, edges[512], edge_n, calls, delays, stretch, stuck;
 unsigned scl_fell_at, scl_low_us[512];
 unsigned gaps[8], gap_edges[8], gap_count;
};
static int low(void *ctx,unsigned pin,unsigned down){
 struct wire *w=ctx;assert(pin<2&&down<2);w->calls++;
 if(pin==XgScl&&!w->low[pin]&&down) w->scl_fell_at=w->delays;
 if(pin==XgScl&&w->low[pin]&&!down){
  assert(w->edge_n < sizeof(w->edges) / sizeof(w->edges[0]));
  w->scl_low_us[w->edge_n]=w->delays-w->scl_fell_at;
  w->edges[w->edge_n++]=!w->low[XgSda];
 }
 w->low[pin]=down;return 1;
}
static int sample(void *ctx,unsigned pin){
 struct wire *w=ctx;assert(pin<2&&!w->low[pin]);
 if(pin==XgScl){if(w->stuck)return 0;if(w->stretch){w->stretch--;return 0;}return 1;}
 assert(w->at<w->n);return (int)w->bits[w->at++];
}
static void delay_us(void *ctx,unsigned us){
 struct wire *w=ctx;
 assert((us>0&&us<=5)||us==1000||us==2000);
 if(us>5){
  assert(!w->low[0]&&!w->low[1]&&w->gap_count<8);
  w->gap_edges[w->gap_count]=w->edge_n;
  w->gaps[w->gap_count++]=us;
 }
 w->delays+=us;
}
static void push(struct wire *w,unsigned bit){
 assert(w->n < sizeof(w->bits) / sizeof(w->bits[0]));
 w->bits[w->n++]=bit;
}
static void send_bits(struct wire *w,unsigned byte){for(int bit=7;bit>=0;bit--)if(byte&(1U<<bit))push(w,1);push(w,0);}
static void receive_word(struct wire *w,unsigned value){
 for(unsigned byte=0;byte<2;byte++)for(int bit=7;bit>=0;bit--)push(w,(value>>(8*byte+bit))&1);
}
static void read_request(struct wire *w,unsigned reg){
 push(w,1);send_bits(w,0xaa);send_bits(w,reg);push(w,1);send_bits(w,0xab);
}
static void queue_word(struct wire *w,unsigned reg,unsigned value){
 read_request(w, reg);
 receive_word(w, value);
 push(w,1);
}
static void prepare(struct wire *w,unsigned reg,unsigned value){
 *w=(struct wire){0};
 queue_word(w, reg, value);
}
static void queue_cells(struct wire *w,unsigned echo,unsigned cell1,unsigned cell2){
 push(w,1);send_bits(w,0xaa);send_bits(w,0x3e);send_bits(w,0x71);send_bits(w,0);
 push(w,1);
 read_request(w, 0x3e);
 receive_word(w, echo);
 receive_word(w, cell1);
 receive_word(w, cell2);
 push(w,1);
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
 const unsigned regs[]={6,8,10,12,44,XgRemainingCapacity,XgFullCapacity,XgCycleCount,XgStateOfHealth};
 for(unsigned i=0;i<sizeof(regs)/sizeof(regs[0]);i++){
  prepare(&w,regs[i],0xa652);value=0;CHECK(xg_read_word(&bus,regs[i],&value)==XgOk&&value==0xa652);
  CHECK(w.at==w.n&&w.edge_n==47);CHECK(byte_at(&w,0)==0xaa&&byte_at(&w,9)==regs[i]&&byte_at(&w,19)==0xab);
  CHECK(w.scl_low_us[18]>=5); // Register ACK falling edge to repeated START SCL release.
  CHECK(w.edges[36]==0&&w.edges[45]==1);CHECK(!w.low[0]&&!w.low[1]);
 }
 for(unsigned reg=0;reg<256;reg++)if(!xg_register_allowed(reg)){
  memset(&w,0,sizeof(w));value=0xbeef;CHECK(xg_read_word(&bus,reg,&value)==XgRegister&&value==0xbeef&&w.calls==0);
 }
 prepare(&w,6,3100);w.bits[0]=0;value=0xbeef;CHECK(xg_read_word(&bus,6,&value)==XgBusy&&value==0xbeef);
 prepare(&w,6,3100);w.bits[9]=0;w.n=10;
 CHECK(xg_read_word(&bus,6,&value)==XgBusy&&value==0xbeef&&w.edge_n==19&&w.at==w.n);
 CHECK(!w.low[XgSda]&&!w.low[XgScl]); // Do not issue a STOP on an occupied bus.
 prepare(&w,6,3100);w.bits[1]=0;value=0xbeef;CHECK(xg_read_word(&bus,6,&value)==XgArbitration&&value==0xbeef&&w.edge_n==1);
 prepare(&w,6,3100);w.bits[5]=1;w.bits[6]=1;w.n=7;value=0xbeef;CHECK(xg_read_word(&bus,6,&value)==XgNack&&value==0xbeef);
 prepare(&w,6,3100);w.stretch=3;CHECK(xg_read_word(&bus,6,&value)==XgOk&&value==3100);
 prepare(&w,6,3100);w.stuck=1;CHECK(xg_read_word(&bus,6,&value)==XgClock&&w.delays==1000);
 struct xg_raw raw={.temperature=3100,.voltage=7700,.soc=50};CHECK(xg_raw_valid(&raw));
 raw.temperature=0;CHECK(!xg_raw_valid(&raw));raw.temperature=3100;raw.voltage=3850;CHECK(!xg_raw_valid(&raw));
 raw.voltage=7700;raw.soc=101;CHECK(!xg_raw_valid(&raw));
 uint16_t cells[2] = {1, 2};
 w=(struct wire){0};queue_cells(&w,0x71,3861,3856);
 CHECK(xg_read_cells(&bus,cells)==XgOk&&cells[0]==3861&&cells[1]==3856);
 CHECK(w.at==w.n&&w.edge_n==120&&w.gap_count==1&&w.gaps[0]==1000&&w.gap_edges[0]==37);
 CHECK(byte_at(&w,0)==0xaa&&byte_at(&w,9)==0x3e&&byte_at(&w,18)==0x71&&byte_at(&w,27)==0);
 CHECK(byte_at(&w,37)==0xaa&&byte_at(&w,46)==0x3e&&byte_at(&w,56)==0xab);
 CHECK(w.scl_low_us[55]>=5); // DA_STATUS1 readback also uses a repeated START.
 for(unsigned i=0;i<6;i++) CHECK(w.edges[73+i*9]==(i==5));
 CHECK(!w.low[0]&&!w.low[1]);
 w=(struct wire){0};queue_cells(&w,0x72,1111,2222);queue_cells(&w,0x71,3742,3799);
 CHECK(xg_read_cells(&bus,cells)==XgOk&&cells[0]==3742&&cells[1]==3799);
 CHECK(w.gap_count==3&&w.gaps[1]==2000&&w.gaps[2]==1000&&w.gap_edges[1]==120);
 w=(struct wire){0};
 for(unsigned i=0;i<4;i++) queue_cells(&w,0x72,1111,2222);
 CHECK(xg_read_cells(&bus,cells)==XgEcho&&cells[0]==3742&&cells[1]==3799);
 CHECK(w.at==w.n&&w.gap_count==7);
 prepare(&w,6,3100);w.bits[1]=0;
 CHECK(xg_read_cells(&bus,cells)==XgArbitration&&w.edge_n==1&&cells[0]==3742);
 prepare(&w,6,3100);w.bits[5]=1;w.bits[6]=1;w.n=7;
 CHECK(xg_read_cells(&bus,cells)==XgNack&&w.edge_n==10&&cells[1]==3799);
 w=(struct wire){.stuck=1};
 CHECK(xg_read_cells(&bus,cells)==XgClock&&w.delays==1000&&cells[0]==3742);
 struct xg_pack pack={0};
 const unsigned soc_values[]={0,49,100,101,49,49};
 for(unsigned i=0;i<sizeof(soc_values)/sizeof(soc_values[0]);i++){
  w=(struct wire){0};queue_cells(&w,0x71,i==4?999:3861,3856);queue_word(&w,0x08,7702);
  queue_word(&w,0x2c,soc_values[i]);queue_word(&w,0x06,3025);
  if(i==5){
   push(&w,1);send_bits(&w,0xaa);w.bits[w.n-1]=1;push(&w,1);
  } else queue_word(&w,0x0c,i==0?139:0xff75);
  if(i<3){
   queue_word(&w,XgRemainingCapacity,i==0?0:2218);
   queue_word(&w,XgFullCapacity,3191);
   queue_word(&w,XgCycleCount,i==0?0:374);
   if(i==0){
    // The optional SOH transaction may NACK without invalidating the pack.
    push(&w,1);send_bits(&w,0xaa);w.bits[w.n-1]=1;push(&w,1);
   } else queue_word(&w,XgStateOfHealth,i==1?94:101);
  }
  struct xg_pack previous=pack;
  enum xg_result expected=i<3?XgOk:i==5?XgNack:XgData;
  CHECK(xg_read_pack(&bus,&pack)==expected&&w.at==w.n);
  if(!expected){
   CHECK(pack.cell_mv[0]==3861&&pack.cell_mv[1]==3856&&pack.pack_mv==7702&&pack.soc==soc_values[i]);
   CHECK(pack.temperature_centi==2940&&pack.current_ua==(i==0?139000:-139000));
   CHECK(pack.remaining_mah==(i==0?0:2218)&&pack.full_mah==3191&&pack.cycles==(i==0?0:374));
   CHECK(pack.soh_percent==(i==1?94:-1));
  } else CHECK(!memcmp(&pack,&previous,sizeof(pack)));
 }
 const unsigned capacities[][3]={{12001,3191,374},{2218,9,374},{2218,12001,374},{2218,3191,5001}};
 for(unsigned i=0;i<sizeof(capacities)/sizeof(capacities[0]);i++){
  w=(struct wire){0};queue_cells(&w,0x71,3861,3856);queue_word(&w,0x08,7702);
  queue_word(&w,0x2c,49);queue_word(&w,0x06,3025);queue_word(&w,0x0c,0xff75);
  queue_word(&w,XgRemainingCapacity,capacities[i][0]);
  queue_word(&w,XgFullCapacity,capacities[i][1]);
  queue_word(&w,XgCycleCount,capacities[i][2]);
  struct xg_pack previous=pack;
  CHECK(xg_read_pack(&bus,&pack)==XgData&&w.at==w.n&&!memcmp(&pack,&previous,sizeof(pack)));
 }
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
