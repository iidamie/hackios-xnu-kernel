/* SPDX-License-Identifier: MIT */
#define main old_gx_main
#include "test-gx-power.c"
#undef main
int main(void){
 old_gx_main();setup(0,0);m.s.hold_oob=1;
 assert(!Ace6GxStart(&ops,&m.s)&&m.s.held_oob&&!m.s.request_cleared&&m.set==1&&!m.clear);
 unsigned before=m.op;assert(Ace6GxStop(&ops,&m.s)&&Ace6GxReleaseHeldOob(&ops,&m.s,0)&&m.op==before&&!Ace6GxCanReturn(&m.s));
 assert(!Ace6GxReleaseHeldOob(&ops,&m.s,1)&&!m.s.held_oob&&m.s.request_cleared&&m.clear==1);
 assert(!Ace6GxStop(&ops,&m.s)&&!Ace6GxFinish(&m.s)&&Ace6GxCanReturn(&m.s));
 for(unsigned effect=0;effect<2;++effect){
  setup(0,0);m.s.hold_oob=1;assert(!Ace6GxStart(&ops,&m.s));m.fail=m.op+1;m.effective=effect;
  assert(Ace6GxReleaseHeldOob(&ops,&m.s,1)&&m.s.phase==4&&m.s.held_oob&&!Ace6GxCanReturn(&m.s)&&!Ace6GxPrepareReturn(&m.s));
  unsigned count=m.op;assert(Ace6GxReleaseHeldOob(&ops,&m.s,1)&&m.op==count);
 }
 setup(0,0);m.s.hold_oob=2;assert(Ace6GxStart(&ops,&m.s)&&!m.op);
 puts("PASS: held OOB admission; cannot clear or power down before CP stop proof; explicit one-shot release, effective/non-effective clear failure retains; existing auto-clear profile unchanged; model only");return 0;
}
