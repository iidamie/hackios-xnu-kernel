#include "SmmuContextLease.h"
#include "ArmSmmu4KLive.h"
#include <stdlib.h>
#include <stdio.h>
#define CHECK(v) do{if(!(v)){fprintf(stderr,"line %d: %s\n",__LINE__,#v);exit(1);}}while(0)
static uint64_t *pool;static unsigned mode;
static int prepare(void *p,unsigned n,unsigned bits,Ace6SmmuBacking *b){(void)p;CHECK(!n&&bits==36);void *data=NULL;CHECK(!posix_memalign((void **)&pool,16384,Ace6WideTableBytes)&&!posix_memalign(&data,16384,0x38000));*b=(Ace6SmmuBacking){(uintptr_t)pool,(uintptr_t)data,UINT64_C(0x910000000),UINT64_C(0x920000000),Ace6WideTableBytes,0x38000};return 0;}
static int topology(void *p,unsigned n,Ace6SmmuContextBank *b,const Ace6SmmuReadReport *r){(void)p;(void)r;CHECK(!n);b->config=(ArmSmmu4KConfig){39,36,b->backing.table_physical,Ace6WideVmAperture/4096};ArmSmmu4KLiveArena arena={b->config,0,Ace6WideVmAperture,0,pool,Ace6WideTableBytes/4096,NULL,0};ArmSmmu4KLiveState state={0};CHECK(!ArmSmmu4KLivePrepare(&arena,&state));b->tables=state.tables;
 const unsigned bad[]={0,1,512,514*512,2*512,1027*512};if(mode)pool[bad[mode-1]]^=UINT64_C(0x1000);return 1;}
static int publish(void *p,unsigned n){(void)p;CHECK(!n);return 0;}
int main(void){Ace6SmmuContextOps ops={0};ops.prepare=prepare;ops.publish=publish;ops.live_topology=topology;Ace6SmmuReadReport r={0};r.output_bits=36;r.global_pages=32;r.idr0=0x4c017e18;r.idr2=0x5511;
 for(mode=0;mode<7;++mode){Ace6SmmuContextLease lease={0};const int result=Ace6ContextPrepareBank(&ops,&lease,&r,0);if(!mode)CHECK(!result&&lease.bank[0].tables.table_pages==Ace6WideTablePages&&lease.bank[0].native_live);else CHECK(result==Ace6ContextTables);free((void *)lease.bank[0].backing.tables);free((void *)lease.bank[0].backing.data);}
 puts("PASS: independent complete wide native topology audit; two root entries, both L2 tables, 1024 L3 tables and padding; six corruption controls; no hardware");return 0;}
