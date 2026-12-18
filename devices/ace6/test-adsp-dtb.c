// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include "power/AdspFirmwareRead.h"
#include "power/AdspPasMetadata.h"
#include "power/AdspPower.h"
#include "power/AdspQmp.h"
#include "power/AdspDtbAuth.h"
static unsigned checks;
#define CHECK(x) do{assert(x);checks++;}while(0)
struct model {uint8_t db[0x20000];uint32_t rsc[0x2000/4],qmp[0x1000/4];unsigned writes,delay,timeout,status_bad,qmp_noack,qmp_busy,ons,offs;};
static struct model hw;
static void put16(uint8_t *p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void put32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static uint32_t rd(void *ctx,uint64_t a){struct model *m=ctx;assert(!(a&3));if(a>=0x81c60000&&a<=0x81c7fffc)return af_u32(m->db+(a-0x81c60000));if(a>=0x16520000&&a<0x16522000)return m->rsc[(a-0x16520000)/4];if(a>=0xc300000&&a<0xc301000)return m->qmp[(a-0xc300000)/4];assert(0);return 0;}
static void wr(void *ctx,uint64_t a,uint32_t v){
 struct model *m=ctx;m->writes++;assert(!(a&3));
 if(a>=0x16520000&&a<0x16522000){unsigned off=(unsigned)(a-0x16520000);if(off==0xd08){m->rsc[0xd04/4]&=~v;return;}m->rsc[off/4]=v;
  for(unsigned n=0;n<3;n++)if(off==0xd00+n*0x2a0+0x24&&v==0x1010000&&!m->timeout){unsigned t=0xd00+n*0x2a0;CHECK(m->rsc[(t+0x2c)/4]==7);uint32_t addr[]={0x30030,0x30040,0x300e0},val[]={7,4,3};for(unsigned i=0;i<3;i++){CHECK(m->rsc[(t+0x38+24*i)/4]==addr[i]&&m->rsc[(t+0x3c+24*i)/4]==val[i]);m->rsc[(t+0x40+24*i)/4]=m->status_bad&&i==1?0:0x10100;}m->rsc[0xd04/4]|=1u<<n;}return;
 }
 if(a>=0xc300000&&a<0xc301000){m->qmp[(a-0xc300000)/4]=v;return;}
 assert(a==0x40600c&&v==0);if(m->qmp_noack)return;
 m->qmp[0x28/4]=m->qmp[0x24/4];m->qmp[0x30/4]=m->qmp[0x2c/4];if(m->qmp[0x2c/4]==0xffff)m->qmp[0x14/4]=0xffff;
 uint32_t bytes = m->qmp[0x100 / 4];
 if (bytes && !m->qmp_busy) {
  const char *s = (const void *)&m->qmp[0x104 / 4];
  CHECK(bytes == 100 || bytes == 64);
  CHECK(strlen(s) < bytes);
  for (size_t i = strlen(s); i < bytes; i++) CHECK(s[i] == 0);
  if (strstr(s, "val: on}")) m->ons++;
  else if (strstr(s, "val: off}")) m->offs++;
  else CHECK(bytes == 64 && !strcmp(s, "{class: wlan_pdc}"));
  m->qmp[0x100 / 4] = 0;
 }
}
static void delay(void *ctx,unsigned us){struct model *m=ctx;assert(us<=1000);m->delay+=us;}
static void fixture(void){
 memset(&hw,0,sizeof(hw));put32(hw.db+4,0x0c0330db);put32(hw.db+8,3);put32(hw.db+12,(3u<<16)|0x100);const char names[3][8]={"lcx.lvl","lmx.lvl","xo.lvl"};uint32_t addr[]={0x30030,0x30040,0x300e0};unsigned levels[3][16]={{0,16,56,64,128,192,256,384},{0,16,192,256,384},{0,32,80,128}};
 for(unsigned n=0;n<3;n++){uint8_t *e=hw.db+144+24*n;memcpy(e,names[n],8);put32(e+16,addr[n]);put32(e+20,(n*32u<<16)|32);for(unsigned i=0;i<16;i++)put16(hw.db+144+0x100+n*32+2*i,levels[n][i]);}
 hw.rsc[0]=0x40000;hw.rsc[3]=(8u<<12)|(8u<<27);hw.rsc[0xd00/4]=0xd;for(unsigned n=0;n<3;n++)hw.rsc[(0xd00+n*0x2a0+0x28)/4]=1;
 hw.qmp[0]=0x4d41494c;hw.qmp[1]=1;hw.qmp[0xc/4]=0xffff;hw.qmp[0x34/4]=128;hw.qmp[0x38/4]=0x100;hw.qmp[0x1c/4]=64;hw.qmp[0x20/4]=0x200;
}
struct secure {unsigned n,fail,prepare_fail,load_fail,finish_fail,prepared,loaded,finished;int64_t status;uint64_t value;};
static struct ap_reply smc(void *ctx,struct ap_request q){struct secure *m=ctx;unsigned n=m->n++;if(q.function==0x42000205)CHECK(m->prepared&&m->loaded&&q.first==0x24);if(n==m->fail)return(struct ap_reply){m->status,m->value,0,0,1};return(struct ap_reply){0,n<5?1:0,0,0,1};}
static int prepare(void *ctx){struct secure *m=ctx;if(m->prepare_fail)return 0;m->prepared=1;return 1;}
static int load(void *ctx){struct secure *m=ctx;if(m->load_fail)return 0;m->loaded=1;return 1;}
static int finish(void *ctx){struct secure *m=ctx;m->finished++;return !m->finish_fail;}
static struct ad_result cycle(struct secure *m){struct ad_io io={{m,smc},prepare,load,finish,m};struct ad_result r;ad_dtb_run(&io,0x27000,&r);return r;}
int main(void){
 struct ax_io io={&hw,rd,wr,delay};struct ax_power p;struct aq_state q;
 const struct aq_io mailbox = {&hw,rd,wr,delay};
 fixture();ax_vote(&io,&p);CHECK(!p.code&&p.restored&&p.triggered&&p.tcs==0&&hw.rsc[0xd00/4]==0xd&&hw.rsc[0xd04/4]==0);CHECK(hw.rsc[0xd24/4]==0&&hw.rsc[0xd2c/4]==0);
 for(unsigned n=0;n<3;n++){fixture();hw.db[144+0x100+n*32+2]^=1;ax_vote(&io,&p);CHECK(p.code==1&&!hw.writes);}
 fixture();put32(hw.db+144+16,0x30031);ax_vote(&io,&p);CHECK(p.code==1&&!hw.writes);
 fixture();hw.rsc[0]=0x90000;ax_vote(&io,&p);CHECK(p.code==2&&!hw.writes);
 fixture();for(unsigned i=0;i<3;i++)hw.rsc[(0xd28+i*0x2a0)/4]=0;ax_vote(&io,&p);CHECK(p.code==3&&!hw.writes);
 fixture();hw.rsc[0xd04/4]=1;ax_vote(&io,&p);CHECK(p.code==3&&!hw.writes&&hw.rsc[0xd04/4]==1);
 fixture();hw.rsc[0xd04/4]=2;ax_vote(&io,&p);CHECK(!p.code&&p.tcs==0&&hw.rsc[0xd04/4]==2);
 fixture();hw.timeout=1;ax_vote(&io,&p);CHECK(p.code==5&&p.triggered&&!p.restored&&hw.delay==100000&&hw.rsc[0xd24/4]==0x1010000);
 fixture();hw.status_bad=1;ax_vote(&io,&p);CHECK(p.code==6&&p.restored);
 fixture();CHECK(aq_open(&mailbox,&q,AQ_ADSP_FRAME));CHECK(q.link_owned&&q.channel_owned);CHECK(aq_send(&mailbox,&q,1)&&aq_send(&mailbox,&q,0)&&aq_close(&mailbox,&q));CHECK(q.closed&&hw.ons==1&&hw.offs==1);
 fixture();hw.qmp[0x24/4]=hw.qmp[0x28/4]=hw.qmp[0x2c/4]=hw.qmp[0x30/4]=hw.qmp[0x14/4]=0xffff;CHECK(aq_open(&mailbox,&q,AQ_ADSP_FRAME)&&!q.link_owned&&!q.channel_owned);CHECK(aq_close(&mailbox,&q)&&hw.qmp[0x24/4]==0xffff&&hw.qmp[0x2c/4]==0xffff);
 for(unsigned i=0;i<4;i++){fixture();if(i==0)hw.qmp[0]=0;if(i==1)hw.qmp[0x38/4]=0x3fc;if(i==2)hw.qmp[0x20/4]=0x110;if(i==3)hw.qmp[0x100/4]=32;CHECK(!aq_open(&mailbox,&q,AQ_ADSP_FRAME)&&!hw.writes);}
 fixture();hw.qmp_noack=1;CHECK(!aq_open(&mailbox,&q,AQ_ADSP_FRAME)&&hw.delay>=1000000);
 fixture();CHECK(aq_open(&mailbox,&q,AQ_ADSP_FRAME));hw.qmp_busy=1;CHECK(!aq_send(&mailbox,&q,1)&&q.pending&&hw.qmp[0x100/4]==100);unsigned before=hw.writes;CHECK(!aq_close(&mailbox,&q)&&hw.writes==before);
 CHECK(!aq_reap(&mailbox,&q)&&!q.on_sent&&hw.writes==before);
 hw.qmp[0x100/4]=0;CHECK(aq_reap(&mailbox,&q)&&q.on_sent&&!q.pending&&!q.code);
 CHECK(aq_reap(&mailbox,&q)&&!q.off_sent&&hw.writes==before);
 CHECK(!aq_send(&mailbox,&q,0)&&q.pending&&!q.off_sent);
 hw.qmp[0x100/4]=0;CHECK(aq_reap(&mailbox,&q)&&q.off_sent&&aq_close(&mailbox,&q));
 fixture();hw.qmp[AQ_LOCAL_SIZE / 4]=103;CHECK(!aq_open(&mailbox,&q,AQ_ADSP_FRAME)&&!hw.writes);
 fixture();hw.qmp[AQ_LOCAL_SIZE / 4]=UINT32_MAX;CHECK(!aq_open(&mailbox,&q,AQ_ADSP_FRAME)&&!hw.writes);
 fixture();CHECK(aq_open(&mailbox,&q,64)&&aq_send_frame(&mailbox,&q,"{class: wlan_pdc}")&&aq_close(&mailbox,&q));
 fixture();CHECK(aq_open(&mailbox,&q,64));hw.qmp[AQ_REMOTE_CHANNEL / 4]=AQ_DOWN;
 before=hw.writes;CHECK(!aq_send_frame(&mailbox,&q,"{class: wlan_pdc}")&&hw.writes==before);
 CHECK(aq_close(&mailbox,&q)&&!q.channel_owned&&!q.link_owned);
 struct secure s={.fail=99};struct ad_result r=cycle(&s);CHECK(!r.code&&r.phase==10&&r.calls==9&&r.authenticated&&r.shutdown&&r.finished&&!r.pinned);
 CHECK(ap_done((struct ap_reply){.value=1ULL<<32})&&!ap_done((struct ap_reply){.value=(1ULL<<32)|1}));
 for(unsigned i=0;i<9;i++){int64_t statuses[]={-1,1,2,3};for(unsigned j=0;j<4;j++){s=(struct secure){.fail=i,.status=statuses[j]};r=cycle(&s);CHECK(r.code!=0);if(i<5)CHECK(!r.init&&!r.pinned);else if(i==5)CHECK(!r.init&&r.pinned==(statuses[j]>0));else if(statuses[j]>0)CHECK(r.pinned&&!r.finished);else if(i<8)CHECK(r.shutdown&&!r.pinned);else CHECK(r.pinned);}}
 s=(struct secure){.fail=99,.prepare_fail=1};r=cycle(&s);CHECK(r.code==4&&!r.init&&!s.loaded);
 s=(struct secure){.fail=99,.load_fail=1};r=cycle(&s);CHECK(r.code==7&&!r.authenticated&&r.shutdown&&!r.pinned);
 s=(struct secure){.fail=99,.finish_fail=1};r=cycle(&s);CHECK(r.code==10&&r.shutdown&&!r.pinned);
 printf("%u power-resource/TCS-restore/QMP-ownership/DTB-auth-gate checks PASS; unknown secure calls stay pinned\n",checks);return 0;
}
