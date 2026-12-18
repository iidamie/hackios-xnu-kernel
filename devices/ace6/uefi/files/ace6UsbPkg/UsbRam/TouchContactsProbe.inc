// SPDX-License-Identifier: MIT
// A 120-second UEFI contact capture; no XNU and no persistent TCM commands.
#include <TouchIdentify.h>
#include <S3910Contacts.h>
STATIC struct ace6_touch_identify ContactIdentify;
STATIC struct ace6_tcm_info ContactInfo;
STATIC struct ace6_tcm_point ContactPoints[10];
STATIC struct ace6_tcm_packet ContactPacket;
STATIC UINT32 ContactState,ContactStep,ContactStatus,ContactFrames,ContactBad,ContactTouchFrames;
STATIC UINT32 ContactDown,ContactMove,ContactUp,ContactMaximum,ContactLastId,ContactLastX,ContactLastY;
STATIC UINT64 ContactBegan,ContactLastPoll;
STATIC UINT8 ContactConfig[ACE6_TCM_MAX];
STATIC uint32_t ContactRead(void *Ctx,uint64_t A) {(VOID)Ctx;MemoryFence();UINT32 V=MmioRead32((UINTN)A);MemoryFence();return V;}
STATIC VOID ContactWrite(void *Ctx,uint64_t A,uint32_t V) {(VOID)Ctx;MemoryFence();MmioWrite32((UINTN)A,V);MemoryFence();}
STATIC VOID ContactDelay(void *Ctx,uint32_t Us) {(VOID)Ctx;MicroSecondDelay(Us);}
STATIC struct ace6_touch_clock_io ContactIo={NULL,ContactRead,ContactWrite,ContactDelay};
STATIC int ContactTransfer(void *Ctx,CONST uint8_t *Tx,uint8_t *Rx,size_t N) {(VOID)Ctx;return ati_wire(&ContactIo,Tx,Rx,N);}
STATIC struct ace6_tcm_bus ContactBus={NULL,ContactTransfer,ContactDelay};
STATIC VOID StopContacts(VOID) {
  if(ContactState==2||ContactState==1) {
    ace6_touch_identify_stop(&ContactIo,&ContactIdentify);
    ContactState=ContactState==2?3:4;
    Log("ACE6 CONTACT CAPTURE STOPPED; frames=%u down=%u move=%u up=%u max=%u\r\n",ContactFrames,ContactDown,ContactMove,ContactUp,ContactMaximum);
  }
}
STATIC BOOLEAN ContactCommand(UINT8 Code,CONST UINT8 *Data,UINTN Bytes) {
  BOOLEAN Good=ace6_tcm_command(&ContactBus,Code,Data,(unsigned)Bytes,&ContactPacket)!=0;
  ContactStatus=ContactPacket.code;return Good;
}
STATIC VOID StartContacts(VOID) {
  ContactState=1;ContactStep=1;
  if(!ace6_touch_identify_start(&ContactIo,&ContactIdentify)){ContactState=4;return;}
  Log("ACE6 CONTACT START identity=%a clock=%a\r\n",ContactIdentify.identity.part,ace6_touch_clock_name(ContactIdentify.clock.code));
  UINT8 Report=0x11,Lbp[]={0x11,2,0},Doze[]={1,1,0};
  ContactStep=2;if(!ContactCommand(6,&Report,1))goto Blocked;
  ContactStep=3;
  BOOLEAN Ready=FALSE;
  for(UINTN I=0;I<5;I++) {
    if(!ContactCommand(0x20,NULL,0))goto Blocked;
    if(ace6_tcm_app_info(&ContactPacket,&ContactInfo)){Ready=TRUE;break;}
    MicroSecondDelay(50000);
  }
  if(!Ready)goto Blocked;
  ContactStep=4;if(!ContactCommand(0x24,Lbp,sizeof(Lbp)))goto Blocked;
  ContactStep=5;if(!ContactCommand(0x24,Doze,sizeof(Doze)))goto Blocked;
  ZeroMem(ContactConfig,sizeof(ContactConfig));CopyMem(ContactConfig,ace6_tcm_layout,sizeof(ace6_tcm_layout));
  ContactStep=6;if(!ContactCommand(0x26,ContactConfig,ContactInfo.config_bytes))goto Blocked;
  ContactStep=7;if(!ContactCommand(0x25,NULL,0)||ContactPacket.n<sizeof(ace6_tcm_layout)||
    CompareMem(ContactPacket.data,ace6_tcm_layout,sizeof(ace6_tcm_layout)))goto Blocked;
  ContactStep=8;if(!ContactCommand(5,&Report,1))goto Blocked;
  ContactState=2;ContactBegan=ContactLastPoll=GetPerformanceCounter();
  Log("ACE6 TOUCH CONTACT SERVICE READY; raw=%ux%u slots=%u; capture limit 120 seconds\r\n",ContactInfo.x,ContactInfo.y,ContactInfo.slots);
  return;
Blocked:
  Log("ACE6 CONTACT SETUP BLOCKED step=%u status=%x bytes=%u\r\n",ContactStep,ContactStatus,ContactPacket.n);StopContacts();
}
STATIC VOID PollContacts(VOID) {
  if(ContactState!=2)return;
  UINT64 Now=GetPerformanceCounter();
  if(Now-ContactBegan>Frequency*120){StopContacts();return;}
  if(Now-ContactLastPoll<Frequency/100)return;ContactLastPoll=Now;
  if(ContactRead(NULL,ati_pin(162)+4)&1)return;
  if(!ace6_tcm_read(&ContactBus,&ContactPacket)){ContactBad++;ContactStep=20;StopContacts();return;}
  if(ContactPacket.code==0x10){ContactBad++;ContactStep=21;StopContacts();return;}
  if(ContactPacket.code!=0x11)return;
  struct ace6_tcm_point Points[10];
  if(!ace6_tcm_decode(&ContactPacket,&ContactInfo,Points)){ContactBad++;return;}
  ContactFrames++;UINT32 Active=0;
  for(UINTN I=0;I<10;I++) {
    if(Points[I].active) {
      Active++;ContactLastId=(UINT32)I;ContactLastX=Points[I].x;ContactLastY=Points[I].y;
      if(!ContactPoints[I].active)ContactDown++;
      else if(Points[I].x!=ContactPoints[I].x||Points[I].y!=ContactPoints[I].y)ContactMove++;
    }else if(ContactPoints[I].active)ContactUp++;
    ContactPoints[I]=Points[I];
  }
  if(Active)ContactTouchFrames++;if(Active>ContactMaximum)ContactMaximum=Active;
}
STATIC BOOLEAN ContactGetVar(CONST CHAR8 *Name,CHAR8 *Text,UINTN Size) {
  if(AsciiStrCmp(Name,"contact-state")==0)AsciiSPrint(Text,Size,"%a",ContactState==0?"NOT_RUN":ContactState==2?"LIVE":ContactState==3?"STOPPED":"BLOCKED");
  else if(AsciiStrCmp(Name,"contact-setup")==0)AsciiSPrint(Text,Size,"step=%u status=%x idphase=%u power=%u",ContactStep,ContactStatus,ContactIdentify.phase,ContactIdentify.power.code);
  else if(AsciiStrCmp(Name,"contact-info")==0)AsciiSPrint(Text,Size,"x=%u y=%u slots=%u cfg=%u payload=%u",ContactInfo.x,ContactInfo.y,ContactInfo.slots,ContactInfo.config_bytes,ContactInfo.payload_bytes);
  else if(AsciiStrCmp(Name,"contact-counts")==0)AsciiSPrint(Text,Size,"frames=%u bad=%u touch=%u",ContactFrames,ContactBad,ContactTouchFrames);
  else if(AsciiStrCmp(Name,"contact-events")==0)AsciiSPrint(Text,Size,"down=%u move=%u up=%u",ContactDown,ContactMove,ContactUp);
  else if(AsciiStrCmp(Name,"contact-maximum")==0)AsciiSPrint(Text,Size,"%u",ContactMaximum);
  else if(AsciiStrCmp(Name,"contact-last")==0)AsciiSPrint(Text,Size,"id=%u rawx=%u rawy=%u",ContactLastId,ContactLastX,ContactLastY);
  else if(AsciiStrCmp(Name,"contact-cleanup")==0)AsciiSPrint(Text,Size,"gpio=%u avdd=%u rsc=%u retained=%u",ContactIdentify.gpio_restored,ContactIdentify.power.avdd_restored,ContactIdentify.power.rsc_restored,ContactIdentify.power.vddi_vote_retained);
  else if(AsciiStrCmp(Name,"contact-packet")==0)AsciiSPrint(Text,Size,"code=%x bytes=%u",ContactPacket.code,ContactPacket.n);
  else if(AsciiStrCmp(Name,"contact-packet0")==0) {
    UINTN At=0;for(UINTN I=0;I<MIN(16,ContactPacket.n);I++)At+=AsciiSPrint(Text+At,Size-At,"%02x",ContactPacket.data[I]);
    if(!At)AsciiSPrint(Text,Size,"empty");
  }else return FALSE;
  return TRUE;
}
