// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include "power/AdspFirmwareRead.h"
#include "power/AdspSmemRead.h"
#include "power/AdspSmp2p.h"
#include "power/AdspPasMetadata.h"
#include "power/AdspMainBoot.h"
static unsigned checks;
#define CHECK(x) do{assert(x);checks++;}while(0)
static uint8_t memory[0x200000];static struct av_state av;static unsigned writes,rings,fail_write;
static void p16(unsigned at,unsigned v){memory[at]=(uint8_t)v;memory[at+1]=(uint8_t)(v>>8);}
static void p32(unsigned at,uint32_t v){for(unsigned i=0;i<4;i++)memory[at+i]=(uint8_t)(v>>(8*i));}
static uint32_t rd(void *ctx,uint32_t off){(void)ctx;assert(!(off&3)&&off<=sizeof(memory)-4);return af_u32(memory+off);}
static int wr(void *ctx,uint32_t off,uint32_t v){(void)ctx;assert(!(off&3)&&off<=sizeof(memory)-4);CHECK((av.allocating&&((off>=av.entry&&off-av.entry<360)||off==av.partition+12))||(av.published&&(off==av.item+4||off==av.item+16||off==av.item+36)));writes++;if(writes==fail_write)return 0;p32(off,v);return 1;}
static void barrier(void *ctx){(void)ctx;}
static void ring(void *ctx){(void)ctx;rings++;}
static struct av_io io={NULL,rd,wr,barrier,ring};
static void fixture(void){
 memset(memory,0,sizeof(memory));writes=rings=0;fail_write=0;
 memcpy(memory+0x1ff000,"$TOC",4);p32(0x1ff004,1);p32(0x1ff008,1);p32(0x1ff020,0x19f000);p32(0x1ff024,0x60000);p16(0x1ff02e,2);p32(0x1ff030,32);
 memcpy(memory+0x19f000,"$PRT",4);p16(0x19f006,2);p32(0x19f008,0x60000);p32(0x19f00c,0x4060);p32(0x19f010,0x60000);
 p16(0x19f020,0xa5a5);p16(0x19f022,478);p32(0x19f024,32);
 p16(0x19f050,0xa5a5);p16(0x19f052,479);p32(0x19f054,0x4000);
}
static unsigned remote(uint32_t state){
 unsigned at=0x19f000+rd(NULL,0x19f00c),data=at+16;p16(at,0xa5a5);p16(at+2,443);p32(at+4,344);p16(at+8,4);p32(data,0x504d5324);p32(data+4,0x101);p32(data+8,2);p32(data+12,0x10010);memcpy(memory+data+20,"slave-kernel",13);p32(data+36,state);p32(0x19f00c,at-0x19f000+360);return data;
}
struct model {unsigned n,fail,prepare_fail,dtb_fail,main_fail,smem_fail,ready_fail,stop_fail,finish_fail,prepared,dtb_loaded,main_loaded,shared,finished,potential;int64_t status;uint64_t value;};
static struct ap_reply call(void *ctx,struct ap_request q){struct model *m=ctx;unsigned n=m->n++;CHECK(q.function==0x42000601||q.first==1||q.first==0x24);
 if(q.function==0x42000205&&q.first==1){CHECK(m->prepared&&m->dtb_loaded&&m->main_loaded&&m->shared);m->potential=1;}
 struct ap_reply a=n==m->fail?(struct ap_reply){m->status,m->value,0,0,1}:(struct ap_reply){0,n<6?1:0,0,0,1};
 if(q.function==0x42000206&&q.first==1&&ap_done(a))m->potential=0;return a;
}
static int prepare(void *p){struct model *m=p;m->prepared=!m->prepare_fail;return m->prepared;}
static int dtb(void *p){struct model *m=p;m->dtb_loaded=!m->dtb_fail;return m->dtb_loaded;}
static int main_load(void *p){struct model *m=p;m->main_loaded=!m->main_fail;return m->main_loaded;}
static int shared(void *p){struct model *m=p;m->shared=!m->smem_fail;return m->shared;}
static int ready(void *p){return !((struct model *)p)->ready_fail;}
static int stop(void *p){return !((struct model *)p)->stop_fail;}
static int finish(void *p){struct model *m=p;CHECK(!m->potential);m->finished++;return !m->finish_fail;}
static struct ab_state run(struct model *m){struct ab_io b={{m,call},m,prepare,dtb,main_load,shared,ready,stop,finish};struct ab_state s;ab_run(&b,&s);return s;}
int main(void){
 fixture();av_allocate(&io,&av);CHECK(!av.code&&av.published&&!av.allocating&&av.item==0x1a3070&&rd(NULL,0x19f00c)==0x41c8&&rings==1);unsigned total=writes;
 for(unsigned i=1;i<=total;i++){fixture();fail_write=i;av_allocate(&io,&av);CHECK(av.code!=0&&!av.allocating);}
 fixture();p32(0x1ff004,2);av_allocate(&io,&av);CHECK(av.code&&!writes);
 fixture();p32(0x19f00c,0x5fff0);av_allocate(&io,&av);CHECK(av.code&&!writes);
 fixture();av_allocate(&io,&av);CHECK(!av_sync(&io,&av));unsigned rx=remote(6);CHECK(av_sync(&io,&av)&&av.ready&&!av.stop_ack);p32(rx+16,1);CHECK(av_sync(&io,&av)&&rd(NULL,av.item+16)==2);
 CHECK(av_stop(&io,&av)&&rd(NULL,av.item+36)==1);p32(rx+36,14);CHECK(av_sync(&io,&av)&&av.stop_ack);av_stop_clear(&io,&av);CHECK(rd(NULL,av.item+36)==0);
 p32(rx+36,1);CHECK(av_sync(&io,&av)&&!av.ready);p32(rx+4,0x102);CHECK(!av_sync(&io,&av));
 struct model m={.fail=99};struct ab_state s=run(&m);CHECK(!s.code&&s.phase==18&&s.calls==14&&s.ready&&s.stop_ack&&s.main_shutdown&&s.dtb_shutdown&&!s.pinned&&s.finished&&!m.potential);
 for(unsigned pos=0;pos<14;pos++)for(unsigned j=0;j<3;j++){
  int64_t status[]={-1,1,2};m=(struct model){.fail=pos,.status=status[j]};s=run(&m);CHECK(s.code!=0);if(status[j]>0&&pos>=6)CHECK(s.pinned&&!s.finished);if(status[j]>0&&pos==11)CHECK(m.potential);
 }
 for(unsigned i=0;i<8;i++){m=(struct model){.fail=99};unsigned *flags[]={&m.prepare_fail,&m.dtb_fail,&m.main_fail,&m.smem_fail,&m.ready_fail,&m.stop_fail,&m.finish_fail,&m.prepare_fail};*flags[i]=1;s=run(&m);CHECK(s.code!=0&&!m.potential);}
 printf("%u SMEM-publication/SMP2P-ownership/main-boot-stop/failure-pinning checks PASS\n",checks);return 0;
}
