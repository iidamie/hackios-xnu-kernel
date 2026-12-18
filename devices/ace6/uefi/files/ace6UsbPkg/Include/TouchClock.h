// SPDX-License-Identifier: MIT
// Ace6 QUP1 SE4 clock acquisition and read-only engine snapshot.
// Addresses/masks: pinned OnePlus gcc-sun.c and geni-se.h (touch-hardware.json).
// No pin, rate, reset, PMIC, FIFO, DMA or command-register writes.
#ifndef ACE6_TOUCH_CLOCK_H
#define ACE6_TOUCH_CLOCK_H
#include <stdint.h>
#define ACE6_TOUCH_VOTE UINT64_C(0x152008)
#define ACE6_TOUCH_BUS_MASK UINT32_C(0x00300000)
#define ACE6_TOUCH_SE_MASK UINT32_C(0x04000000)
#define ACE6_TOUCH_MASK (ACE6_TOUCH_BUS_MASK | ACE6_TOUCH_SE_MASK)
#define ACE6_TOUCH_ENGINE UINT64_C(0xa90000)
enum ace6_touch_clock_code {
  TouchClockUnreadable, TouchClockBusTimeout, TouchClockSeTimeout,
  TouchClockVoteRejected, TouchClockEngineUnreadable, TouchClockCaptured,
  TouchClockRestoreFailed
};
struct ace6_touch_clock_io {
  void *ctx;
  uint32_t (*read)(void *, uint64_t);
  void (*write)(void *, uint64_t, uint32_t);
  void (*delay)(void *, uint32_t);
};
struct ace6_touch_clock {
  enum ace6_touch_clock_code code;
  uint32_t before, enabled, restored, added, writes, restore_ok, captured;
  uint32_t branches_before[3], branches_on[3];
  // Read-only root-clock command/config/M/N/D and selected SE state.
  uint32_t root[5], engine[8];
  uint32_t gpio_cfg[6], gpio_io[6];
};
static const char *ace6_touch_clock_name(enum ace6_touch_clock_code c) {
  switch(c) {
    case TouchClockBusTimeout:return "BUS_CLOCK_TIMEOUT";
    case TouchClockSeTimeout:return "SE_CLOCK_TIMEOUT";
    case TouchClockVoteRejected:return "VOTE_REJECTED";
    case TouchClockEngineUnreadable:return "ENGINE_UNREADABLE";
    case TouchClockCaptured:return "ENGINE_STATE_CAPTURED";
    case TouchClockRestoreFailed:return "RESTORE_FAILED";
    default:return "GCC_UNREADABLE";
  }
}
static int ace6_touch_clock_wait(struct ace6_touch_clock_io *io, uint64_t a) {
  for(unsigned i=0;i<1000;i++) {
    uint32_t v=io->read(io->ctx,a);
    if(v==UINT32_MAX)return 0;
    if(!(v&UINT32_C(0x80000000)))return 1;
    io->delay(io->ctx,10);
  }
  return 0;
}
static int ace6_touch_clock_vote(struct ace6_touch_clock_io *io,
    struct ace6_touch_clock *r,uint32_t mask) {
  uint32_t v=io->read(io->ctx,ACE6_TOUCH_VOTE);
  if(v==UINT32_MAX)return 0;
  uint32_t add=mask&~v;
  if(add) {
    // Only bits this invocation acquired can be released on exit.
    r->added|=add;r->writes++;
    io->write(io->ctx,ACE6_TOUCH_VOTE,v|add);
  }
  r->enabled=io->read(io->ctx,ACE6_TOUCH_VOTE);
  return r->enabled!=UINT32_MAX&&(r->enabled&mask)==mask;
}
static void ace6_touch_clock_probe(struct ace6_touch_clock_io *io,
    struct ace6_touch_clock *r) {
  static const uint64_t branch[]={0x1183cc,0x123140,0x123144};
  static const unsigned pins[]={48,49,50,51,161,162};
  static const unsigned offsets[]={0x68,0x40,0x64,0xe24,0xe28,0x48,0x7c,0x800};
  *r=(struct ace6_touch_clock){0};
  r->before=io->read(io->ctx,ACE6_TOUCH_VOTE);
  r->enabled=r->restored=r->before;
  for(unsigned i=0;i<6;i++) {
    uint64_t a=UINT64_C(0xf100000)+(uint64_t)pins[i]*0x1000;
    r->gpio_cfg[i]=io->read(io->ctx,a);r->gpio_io[i]=io->read(io->ctx,a+4);
  }
  // Do not touch any clock when the initial snapshot is inaccessible.
  if(r->before==UINT32_MAX)return;
  for(unsigned i=0;i<3;i++) {
    r->branches_before[i]=io->read(io->ctx,branch[i]);
    if(r->branches_before[i]==UINT32_MAX)return;
  }
  if(!ace6_touch_clock_vote(io,r,ACE6_TOUCH_BUS_MASK)) {
    r->code=TouchClockVoteRejected;goto restore;
  }
  if(!ace6_touch_clock_wait(io,branch[1])||!ace6_touch_clock_wait(io,branch[2])) {
    r->code=TouchClockBusTimeout;goto restore;
  }
  if(!ace6_touch_clock_vote(io,r,ACE6_TOUCH_MASK)) {
    r->code=TouchClockVoteRejected;goto restore;
  }
  if(!ace6_touch_clock_wait(io,branch[0])) {
    r->code=TouchClockSeTimeout;goto restore;
  }
  for(unsigned i=0;i<3;i++)r->branches_on[i]=io->read(io->ctx,branch[i]);
  // Recheck all gates together before the first SE read.
  for(unsigned i=0;i<3;i++)if(r->branches_on[i]&UINT32_C(0x80000000)) {
    r->code=TouchClockSeTimeout;goto restore;
  }
  for(unsigned i=0;i<5;i++)r->root[i]=io->read(io->ctx,UINT64_C(0x1183dc)+4*i);
  for(unsigned i=0;i<8;i++) {
    r->engine[i]=io->read(io->ctx,ACE6_TOUCH_ENGINE+offsets[i]);
    if(r->engine[i]==UINT32_MAX) {
      r->code=TouchClockEngineUnreadable;goto restore;
    }
  }
  r->captured=1;r->code=TouchClockCaptured;
restore:
  // Preserve votes owned before this call and unrelated votes changed meanwhile.
  r->restored=io->read(io->ctx,ACE6_TOUCH_VOTE);
  if(r->added&&r->restored!=UINT32_MAX) {
    io->write(io->ctx,ACE6_TOUCH_VOTE,r->restored&~r->added);r->writes++;
    r->restored=io->read(io->ctx,ACE6_TOUCH_VOTE);
  }
  r->restore_ok=r->restored!=UINT32_MAX&&
    (r->restored&ACE6_TOUCH_MASK)==(r->before&ACE6_TOUCH_MASK);
  if(!r->restore_ok)r->code=TouchClockRestoreFailed;
}
#endif
