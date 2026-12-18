// SPDX-License-Identifier: MIT
// Host-triggered bounded probe; results survive USB resets and export via getvar.
#include <TouchClock.h>
STATIC struct ace6_touch_clock TouchClock;
STATIC BOOLEAN TouchClockDone;
STATIC uint32_t TouchClockRead(void *Context,uint64_t Address) {
  (VOID)Context;MemoryFence();UINT32 Value=MmioRead32((UINTN)Address);MemoryFence();return Value;
}
STATIC VOID TouchClockWrite(void *Context,uint64_t Address,uint32_t Value) {
  (VOID)Context;MemoryFence();MmioWrite32((UINTN)Address,Value);MemoryFence();
}
STATIC VOID TouchClockDelay(void *Context,uint32_t Us) {
  (VOID)Context;MicroSecondDelay(Us);
}
STATIC VOID RunTouchClockProbe(VOID) {
  struct ace6_touch_clock_io Io={NULL,TouchClockRead,TouchClockWrite,TouchClockDelay};
  ace6_touch_clock_probe(&Io,&TouchClock);TouchClockDone=TRUE;
  Log("ACE6 TOUCH CLOCK CAPTURE COMPLETE; state=%a captured=%u restored=%u writes=%u bus_transactions=0\r\n",
    ace6_touch_clock_name(TouchClock.code),TouchClock.captured,TouchClock.restore_ok,TouchClock.writes);
}
STATIC BOOLEAN TouchClockGetVar(CONST CHAR8 *Name,CHAR8 *Text,UINTN Size) {
  if(AsciiStrCmp(Name,"touch-state")==0) {
    AsciiSPrint(Text,Size,"%a",TouchClockDone?ace6_touch_clock_name(TouchClock.code):"NOT_RUN");return TRUE;
  }
  if(!TouchClockDone)return FALSE;
  if(AsciiStrCmp(Name,"touch-flags")==0)
    AsciiSPrint(Text,Size,"captured=%u restored=%u writes=%u",TouchClock.captured,TouchClock.restore_ok,TouchClock.writes);
  else if(AsciiStrCmp(Name,"touch-votes")==0)
    AsciiSPrint(Text,Size,"%08x %08x %08x %08x",TouchClock.before,TouchClock.enabled,TouchClock.restored,TouchClock.added);
  else if(AsciiStrCmp(Name,"touch-clocks-before")==0)
    AsciiSPrint(Text,Size,"%08x %08x %08x",TouchClock.branches_before[0],TouchClock.branches_before[1],TouchClock.branches_before[2]);
  else if(AsciiStrCmp(Name,"touch-clocks-on")==0)
    AsciiSPrint(Text,Size,"%08x %08x %08x",TouchClock.branches_on[0],TouchClock.branches_on[1],TouchClock.branches_on[2]);
  else if(AsciiStrCmp(Name,"touch-root")==0)
    AsciiSPrint(Text,Size,"%08x %08x %08x %08x %08x",TouchClock.root[0],TouchClock.root[1],TouchClock.root[2],TouchClock.root[3],TouchClock.root[4]);
  else if(AsciiStrCmp(Name,"touch-se0")==0)
    AsciiSPrint(Text,Size,"%08x %08x %08x %08x",TouchClock.engine[0],TouchClock.engine[1],TouchClock.engine[2],TouchClock.engine[3]);
  else if(AsciiStrCmp(Name,"touch-se1")==0)
    AsciiSPrint(Text,Size,"%08x %08x %08x %08x",TouchClock.engine[4],TouchClock.engine[5],TouchClock.engine[6],TouchClock.engine[7]);
  else {
    STATIC CONST CHAR8 *Keys[]={"touch-gpio48","touch-gpio49","touch-gpio50","touch-gpio51","touch-gpio161","touch-gpio162"};
    for(UINTN I=0;I<ARRAY_SIZE(Keys);I++)if(AsciiStrCmp(Name,Keys[I])==0) {
      AsciiSPrint(Text,Size,"%08x %08x",TouchClock.gpio_cfg[I],TouchClock.gpio_io[I]);return TRUE;
    }
    return FALSE;
  }
  return TRUE;
}
