// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "power/AdspFirmwareRead.h"
#include "power/AdspFirmwareLayout.h"
#include "power/AdspImagePlan.h"
#include "power/AdspPasMetadata.h"
static unsigned checks;
#define CHECK(v) do{assert(v);checks++;}while(0)
static void put32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
struct mock {unsigned n,fail;int64_t status;uint64_t value;struct ap_request q[8];};
static struct ap_reply call(void *ctx,struct ap_request q){
 struct mock *m=ctx;assert(m->n<8);unsigned n=m->n++;m->q[n]=q;
 assert(q.function!=0x42000205); // This milestone has no AUTH_AND_RESET path.
 if(n==m->fail)return (struct ap_reply){m->status,m->value,0x123,0x456,1};
 return (struct ap_reply){0,n<4?1:0,0,0,1};
}
static struct ap_result cycle(struct mock *m,uint32_t memory){struct ap_io io={m,call};struct ap_result r;ap_dtb_metadata(&io,AP_METADATA_BASE,4044,0x9ed80000,memory,&r);return r;}
int main(int argc,char **argv){
 CHECK(argc==2);FILE *f=fopen(argv[1],"rb");CHECK(f);uint8_t *p=malloc(ACE6_ADSP_FW_BYTES);CHECK(p);CHECK(fread(p,1,ACE6_ADSP_FW_BYTES,f)==ACE6_ADSP_FW_BYTES);fclose(f);
 struct ai_plan main,dtb,r;ai_plan_make(p,ACE6_ADSP_FW_BYTES,0,&main);ai_plan_make(p,ACE6_ADSP_FW_BYTES,1,&dtb);
 printf("plans main code=%u segments=%u link=%x mem=%x; dtb code=%u segments=%u link=%x mem=%x\n",main.code,main.segments,main.link_base,main.memory_bytes,dtb.code,dtb.segments,dtb.link_base,dtb.memory_bytes);
 CHECK(!main.code&&main.segments==53&&main.link_base==0x9f300000&&main.memory_bytes==0x5080000&&main.metadata_bytes==8204);
 CHECK(!dtb.code&&dtb.segments==1&&dtb.link_base==0x9f280000&&dtb.memory_bytes==0x27000&&dtb.metadata_bytes==4044);
 for(unsigned i=0;i<main.segments;i++){CHECK(main.segment[i].offset<=main.reservation&&main.segment[i].memory<=main.reservation-main.segment[i].offset);CHECK(main.segment[i].bytes<=main.segment[i].memory);}
 for(unsigned n=0;n<128;n++){ai_plan_make(p,n,0,&r);CHECK(r.code!=0);}
 ai_plan_make(NULL,ACE6_ADSP_FW_BYTES,0,&r);CHECK(r.code);ai_plan_make(p,ACE6_ADSP_FW_BYTES,2,&r);CHECK(r.code);
 uint8_t saved[0x4000];memcpy(saved,p+main.metadata,main.metadata_bytes);unsigned fields[]={16,18,28,40,42,44};
 for(unsigned i=0;i<sizeof(fields)/sizeof(fields[0]);i++){put32(p+main.metadata+fields[i],UINT32_MAX);ai_plan_make(p,ACE6_ADSP_FW_BYTES,0,&r);CHECK(r.code);memcpy(p+main.metadata,saved,main.metadata_bytes);}
 for(unsigned i=0;i<main.segments;i++){
  uint8_t *ph=p+main.metadata+52+32*main.segment[i].index;
  put32(ph+16,UINT32_MAX);ai_plan_make(p,ACE6_ADSP_FW_BYTES,0,&r);CHECK(r.code);memcpy(p+main.metadata,saved,main.metadata_bytes);
  put32(ph+12,0xffffff00);ai_plan_make(p,ACE6_ADSP_FW_BYTES,0,&r);CHECK(r.code);memcpy(p+main.metadata,saved,main.metadata_bytes);
 }
 CHECK(ap_workspace(0xc0000000,0x2000000,0x4000000,0xc2000000,0x400000,AP_METADATA_BASE,AP_METADATA_BYTES));
 CHECK(!ap_workspace(0xc0000000,0x2000001,0x4000000,0xc2000000,0x400000,AP_METADATA_BASE,AP_METADATA_BYTES));
 CHECK(!ap_workspace(0xc0000000,0x2000000,0x4000000,0xc2000000,0x400000,0xc23ff000,AP_METADATA_BYTES));
 CHECK(!ap_workspace(0xc0000000,0x2000000,0x4000000,0xc2000000,0x400000,AP_METADATA_BASE,UINT64_MAX));
 struct mock m={.fail=99};struct ap_result out=cycle(&m,dtb.memory_bytes);
 CHECK(!out.code&&out.phase==6&&out.calls==7&&out.available==7&&out.init_accepted&&out.setup_accepted&&out.shutdown_accepted&&!out.metadata_pinned);
 CHECK(m.q[4].function==0x42000201&&m.q[4].arginfo==0x82&&m.q[4].first==0x24&&m.q[4].second==AP_METADATA_BASE);
 CHECK(m.q[5].function==0x42000202&&m.q[5].arginfo==3&&m.q[5].second==0x9ed80000&&m.q[5].third==0x27000);
 CHECK(m.q[6].function==0x42000206&&m.q[6].first==0x24);
 for(unsigned pos=0;pos<7;pos++){
  int64_t statuses[]={-12,-1,1,2,3,INT64_MIN};
  for(unsigned j=0;j<sizeof(statuses)/sizeof(statuses[0]);j++){
   m=(struct mock){.fail=pos,.status=statuses[j]};out=cycle(&m,dtb.memory_bytes);CHECK(out.code!=0);
   if(pos<4)CHECK(!out.init_accepted&&!out.metadata_pinned&&m.n==pos+1);
   else if(pos==4)CHECK(!out.init_accepted&&out.metadata_pinned==(statuses[j]>0)&&m.n==5);
   else if(pos==5&&statuses[j]<0)CHECK(out.shutdown_accepted&&!out.metadata_pinned&&m.n==7);
   else CHECK(out.metadata_pinned&&m.n==pos+1);
  }
  m=(struct mock){.fail=pos,.value=99};out=cycle(&m,dtb.memory_bytes);CHECK(out.code!=0);
 }
 m=(struct mock){.fail=99};struct ap_io io={&m,call};
 ap_dtb_metadata(&io,AP_METADATA_BASE+1,4044,0x9ed80000,0x27000,&out);CHECK(out.code==1&&!m.n);
 ap_dtb_metadata(&io,AP_METADATA_BASE,0x4001,0x9ed80000,0x27000,&out);CHECK(out.code==1&&!m.n);
 ap_dtb_metadata(&io,AP_METADATA_BASE,4044,0x9ee00000,0x27000,&out);CHECK(out.code==1&&!m.n);
 ap_dtb_metadata(&io,AP_METADATA_BASE,4044,0x9ed80000,0x80001,&out);CHECK(out.code==1&&!m.n);
 ap_dtb_metadata(NULL,AP_METADATA_BASE,4044,0x9ed80000,0x27000,&out);CHECK(out.code==1);
 free(p);printf("%u split-ELF/metadata-workspace/SMC-order/failure-pinning checks PASS; no AUTH_AND_RESET\n",checks);return 0;
}
