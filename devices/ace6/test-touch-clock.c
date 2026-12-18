// SPDX-License-Identifier: MIT
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "uefi/files/ace6UsbPkg/Include/TouchClock.h"
struct fake {
  uint32_t vote,initial,unrelated;
  unsigned reads_se,writes,delays,timeout,deny,restore_fail,invalid,drop;
};
static uint32_t read32(void *ctx,uint64_t a) {
  struct fake *f=ctx;
  if(a==ACE6_TOUCH_VOTE)return f->invalid==1?UINT32_MAX:f->vote;
  if(a==0x1183cc||a==0x123140||a==0x123144) {
    if(f->invalid==2)return UINT32_MAX;
    if(f->drop&&f->reads_se==0&&f->writes&&a==0x123144&&f->delays==0) {
      f->delays=1;return UINT32_C(0x80000000);
    }
    uint32_t mask=a==0x1183cc?ACE6_TOUCH_SE_MASK:a==0x123140?0x100000:0x200000;
    if((f->vote&mask)!=mask||f->timeout==(a==0x1183cc?2u:1u))return UINT32_C(0x80000000);
    return 0x08000000;
  }
  if(a>=ACE6_TOUCH_ENGINE&&a<ACE6_TOUCH_ENGINE+0x4000) {
    assert((f->vote&ACE6_TOUCH_MASK)==ACE6_TOUCH_MASK);
    assert(!f->timeout);f->reads_se++;
    f->vote|=f->unrelated;
    if(f->invalid==3)return UINT32_MAX;
    return a==ACE6_TOUCH_ENGINE+0x68?0x101:0;
  }
  assert((a>=0xf130000&&a<=0xf1a2004)||(a>=0x1183dc&&a<=0x1183ec));
  return 0;
}
static void write32(void *ctx,uint64_t a,uint32_t v) {
  struct fake *f=ctx;assert(a==ACE6_TOUCH_VOTE);
  assert(((v^f->vote)&~ACE6_TOUCH_MASK)==0);f->writes++;
  if(f->deny&&v&ACE6_TOUCH_SE_MASK)return;
  if(f->restore_fail&&(f->vote&ACE6_TOUCH_SE_MASK)&&!(v&ACE6_TOUCH_SE_MASK))return;
  f->vote=v;
}
static void wait_us(void *ctx,uint32_t us) {struct fake *f=ctx;assert(us==10);f->delays++;}
static struct ace6_touch_clock probe(struct fake *f) {
  struct ace6_touch_clock r;struct ace6_touch_clock_io io={f,read32,write32,wait_us};
  f->initial=f->vote;ace6_touch_clock_probe(&io,&r);
  if(!f->restore_fail)assert((f->vote&ACE6_TOUCH_MASK)==(f->initial&ACE6_TOUCH_MASK));
  assert(f->delays<=1001);return r;
}
int main(void) {
  struct fake f={.vote=0x423c0b80};struct ace6_touch_clock r=probe(&f);
  assert(r.code==TouchClockCaptured&&r.restore_ok&&r.captured&&f.reads_se==8);
  assert(f.vote==0x423c0b80&&f.writes==2);
  f=(struct fake){.vote=0,.unrelated=0x80};r=probe(&f);
  assert(r.code==TouchClockCaptured&&f.vote==0x80&&f.writes==3);
  f=(struct fake){.vote=ACE6_TOUCH_MASK};r=probe(&f);assert(r.restore_ok&&f.writes==0);
  f=(struct fake){.timeout=1};r=probe(&f);assert(r.code==TouchClockBusTimeout&&r.restore_ok&&!f.reads_se);
  f=(struct fake){.timeout=2};r=probe(&f);assert(r.code==TouchClockSeTimeout&&r.restore_ok&&!f.reads_se);
  f=(struct fake){.deny=1};r=probe(&f);assert(r.code==TouchClockVoteRejected&&r.restore_ok&&!f.reads_se);
  f=(struct fake){.invalid=1};r=probe(&f);assert(r.code==TouchClockUnreadable&&!f.writes&&!f.reads_se);
  f=(struct fake){.invalid=2};r=probe(&f);assert(r.code==TouchClockUnreadable&&!f.writes&&!f.reads_se);
  f=(struct fake){.invalid=3};r=probe(&f);assert(r.code==TouchClockEngineUnreadable&&r.restore_ok&&!r.captured);
  f=(struct fake){.restore_fail=1};r=probe(&f);assert(r.code==TouchClockRestoreFailed&&!r.restore_ok);
  assert(strcmp(ace6_touch_clock_name(r.code),"RESTORE_FAILED")==0);
  puts("Touch clock probe: 10 cases PASS; gated SE inaccessible, only acquired vote bits released, no other MMIO stores.");
  return 0;
}
