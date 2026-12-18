// SPDX-License-Identifier: MIT
#include <TouchIdentify.h>
STATIC struct ace6_touch_identify TouchIdentify;
STATIC BOOLEAN TouchIdentifyDone;
STATIC uint32_t TouchIdentifyRead(void *Context,uint64_t Address) {
  (VOID)Context;MemoryFence();UINT32 V=MmioRead32((UINTN)Address);MemoryFence();return V;
}
STATIC VOID TouchIdentifyWrite(void *Context,uint64_t Address,uint32_t Value) {
  (VOID)Context;MemoryFence();MmioWrite32((UINTN)Address,Value);MemoryFence();
}
STATIC VOID TouchIdentifyDelay(void *Context,uint32_t Us) {(VOID)Context;MicroSecondDelay(Us);}
STATIC VOID RunTouchIdentify(VOID) {
  struct ace6_touch_clock_io Io={NULL,TouchIdentifyRead,TouchIdentifyWrite,TouchIdentifyDelay};
  ace6_touch_identify(&Io,&TouchIdentify);TouchIdentifyDone=TRUE;
  Log("ACE6 TOUCH IDENTIFY RESULT phase=%u power=%u protocol=%u clock=%a bytes=%u\r\n",
    TouchIdentify.phase,TouchIdentify.power.code,TouchIdentify.protocol,
    ace6_touch_clock_name(TouchIdentify.clock.code),TouchIdentify.spi_bytes);
  Log("ACE6 TOUCH CLEANUP gpio=%u avdd=%u rsc=%u; VDDI 1.8V vote retained=%u until reboot\r\n",
    TouchIdentify.gpio_restored,TouchIdentify.power.avdd_restored,TouchIdentify.power.rsc_restored,TouchIdentify.power.vddi_vote_retained);
  if(TouchIdentify.passed)Log("ACE6 S3910 APPLICATION IDENTITY PASS; contacts not tested.\r\n");
  else Log("ACE6 TOUCH IDENTIFY NOT CONFIRMED; inspect USB results.\r\n");
}
STATIC BOOLEAN TouchIdentifyGetVar(CONST CHAR8 *Name,CHAR8 *Text,UINTN Size) {
  struct ace6_touch_identify *R=&TouchIdentify;struct ace6_touch_power *P=&R->power;
  if(AsciiStrCmp(Name,"identify-state")==0) {
    AsciiSPrint(Text,Size,"%a",!TouchIdentifyDone?"NOT_RUN":R->passed?"APPLICATION_IDENTITY_PASS":"NOT_CONFIRMED");return TRUE;
  }
  if(!TouchIdentifyDone)return FALSE;
  if(AsciiStrCmp(Name,"identify-phase")==0)AsciiSPrint(Text,Size,"phase=%u power=%u protocol=%u bytes=%u",R->phase,P->code,R->protocol,R->spi_bytes);
  else if(AsciiStrCmp(Name,"identify-cleanup")==0)AsciiSPrint(Text,Size,"gpio=%u avdd=%u rsc=%u vddi_retained=%u",R->gpio_restored,P->avdd_restored,P->rsc_restored,P->vddi_vote_retained);
  else if(AsciiStrCmp(Name,"identify-rsc")==0)AsciiSPrint(Text,Size,"%08x %08x slot=%u resource=%x",P->rsc_id,P->rsc_config,P->tcs,P->resource);
  else if(AsciiStrCmp(Name,"identify-tcs")==0)AsciiSPrint(Text,Size,"%08x %08x",P->tcs_status[0],P->tcs_status[1]);
  else if(AsciiStrCmp(Name,"identify-spmi")==0)AsciiSPrint(Text,Size,"%08x groups=%u apid=%u matches=%u",P->arb_id,P->groups,P->apid,P->matches);
  else if(AsciiStrCmp(Name,"identify-owner")==0)AsciiSPrint(Text,Size,"owner=%x status=%x type=%02x subtype=%02x",P->owner,P->spmi_status,P->type,P->subtype);
  else if(AsciiStrCmp(Name,"identify-pmic")==0)AsciiSPrint(Text,Size,"%02x %02x %02x %02x %02x %02x %02x changed=%02x",P->pmic[0],P->pmic[1],P->pmic[2],P->pmic[3],P->pmic[4],P->pmic[5],P->pmic[6],P->changed);
  else if(AsciiStrCmp(Name,"identify-part")==0)AsciiSPrint(Text,Size,"%a",R->identity.part);
  else if(AsciiStrCmp(Name,"identify-info")==0)AsciiSPrint(Text,Size,"v=%u mode=%u build=%x wr=%u rd=%u",R->identity.version,R->identity.mode,R->identity.build,R->identity.max_write,R->identity.max_read);
  else if(AsciiStrCmp(Name,"identify-header")==0)AsciiSPrint(Text,Size,"%02x%02x%02x%02x irq=%08x",R->header[0],R->header[1],R->header[2],R->header[3],R->irq_before);
  else if(AsciiStrCmp(Name,"identify-clock")==0)AsciiSPrint(Text,Size,"%a fw=%x restored=%u",ace6_touch_clock_name(R->clock.code),R->clock.engine[0],R->clock.restore_ok);
  else {
    STATIC CONST CHAR8 *Keys[]={"identify-body0","identify-body1","identify-body2"};
    for(UINTN I=0;I<3;I++)if(AsciiStrCmp(Name,Keys[I])==0) {
      UINTN At=0;for(UINTN J=16*I;J<MIN(16*(I+1),39);J++)At+=AsciiSPrint(Text+At,Size-At,"%02x",R->body[J]);return TRUE;
    }
    return FALSE;
  }
  return TRUE;
}
