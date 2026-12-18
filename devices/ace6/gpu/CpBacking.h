/* SPDX-License-Identifier: MIT */
#ifndef ACE6_CP_BACKING_H
#define ACE6_CP_BACKING_H
#include "NativeVmGeometry.h"
#include "NativeAdrenoMemory.h"
#include "NativeAdrenoFirmware.h"
#include "A830Cp.h"
#include "generated/Ace6GpuFirmwarePins.h"
#include "CpBufferLayout.h"
#include "CpExecutionMemory.h"
#include "MemWriteContract.h"
#include "CoherenceReadPlan.h"
#include <string.h>
/* Native16 packed backing for the pinned CP's six fixed GPU ranges.
 * Permissions match NativeAdrenoGpuContext: RX microcode, privileged RO
 * ring, privileged RW data. CPU native pages never mix these objects.
 * This class does not map an SMMU, write MMIO or start SQE/CP. */
class Ace6CpBacking final {
 NativeAdrenoMemory tables_,data_;
 uint32_t phase_=0,held_=0;
 size_t table_bytes_=Ace6CpTableBytes;
 size_t sqe_bytes_=0,aqe_bytes_=0;
 NativeAdrenoFirmwareView sqe_{},aqe_{};
 IOReturn retain(IOReturn rc){phase_=4;if(data_.backed())data_.quarantine();if(tables_.backed())tables_.quarantine();return rc;}
 IOReturn release(){
  if((held_&2)&&data_.retireAfterQuiescence())return retain(kIOReturnIOError);held_&=~2u;
  if((held_&1)&&tables_.retireAfterQuiescence())return retain(kIOReturnIOError);held_&=~1u;
  if(data_.release()||tables_.release())return retain(kIOReturnIOError);phase_=3;return kIOReturnSuccess;
 }
public:
 bool canReturn()const{return (phase_==0||phase_==3)&&!data_.backed()&&!tables_.backed();}
 uint32_t phase()const{return phase_;}
 const NativeAdrenoMemory &data()const{return data_;}
 const NativeAdrenoMemory &tables()const{return tables_;}
 NativeAdrenoMemory &ownedTables(){return tables_;}
 NativeAdrenoMemory &ownedData(){return data_;}
 IOReturn prepare(const uint8_t *sqe,size_t sn,const uint8_t *aqe,size_t an,size_t table_bytes=Ace6CpTableBytes){
  if(phase_||data_.backed()||tables_.backed())return kIOReturnBusy;
  if(table_bytes!=16384&&table_bytes!=32768&&table_bytes!=49152&&table_bytes!=Ace6WideTableBytes)return kIOReturnBadArgument;table_bytes_=table_bytes;
  const NativeAdrenoFirmwareRules sr={ACE6_GPU_FW_SQE_BYTES,ACE6_GPU_FW_SQE_SHA256},ar={ACE6_GPU_FW_AQE_BYTES,ACE6_GPU_FW_AQE_SHA256};
  IOReturn rc=NativeAdrenoFirmware::validate(sqe,sn,&sr,&sqe_);if(rc)return rc;
  rc=NativeAdrenoFirmware::validate(aqe,an,&ar,&aqe_);if(rc)return rc;
  rc=tables_.allocate(table_bytes_,36,true,table_bytes_);if(rc){if(tables_.backed())return retain(rc);return rc;}
  rc=data_.allocate(Ace6CpBackingBytes,36,true,Ace6CpBackingBytes);
  if(rc){if(data_.backed())return retain(rc);if(tables_.release())return retain(rc);return rc;}
  if(!tables_.mapping()||!data_.mapping()||tables_.spanCount()!=1||data_.spanCount()!=1||
   tables_.backingBytes()!=table_bytes_||data_.backingBytes()!=Ace6CpBackingBytes||
   tables_.spans()[0].bytes!=table_bytes_||data_.spans()[0].bytes!=Ace6CpBackingBytes||
   ((tables_.spans()[0].physical|data_.spans()[0].physical)&16383))return retain(kIOReturnUnsupported);
  rc=data_.makeWriteCombined();if(rc)return retain(rc);
  auto *p=static_cast<uint8_t *>(data_.mapping());memset(p,0,Ace6CpBackingBytes);
  rc=A830Cp::stageMicrocode(sqe,sn,p,Ace6CpRanges[0].bytes,&sqe_bytes_);if(rc)return retain(rc);
  rc=A830Cp::stageMicrocode(aqe,an,p+Ace6CpRanges[1].offset,Ace6CpRanges[1].bytes,&aqe_bytes_);if(rc)return retain(rc);
  phase_=1;return kIOReturnSuccess;
 }
 bool check(bool quiesced=false)const{
  if((phase_!=1&&!(phase_==2&&quiesced))||!data_.mapping()||sqe_bytes_!=sqe_.length-4||aqe_bytes_!=aqe_.length-4)return false;
  const auto *p=static_cast<const uint8_t *>(data_.mapping());
  for(uint32_t n=0;n<Ace6CpBackingBytes;++n){
   uint8_t want=0;
   if(n<sqe_bytes_)want=sqe_.bytes[n+4];
   else if(n>=Ace6CpRanges[1].offset&&n-Ace6CpRanges[1].offset<aqe_bytes_)want=aqe_.bytes[n-Ace6CpRanges[1].offset+4];
   if(p[n]!=want)return false;
  }return true;
 }
 bool coldCheckAfterQuiescence(){
  return phase_==2&&!data_.acquireDeviceWrites(0,data_.bytes())&&check(true);
 }
 bool armExecution(){return phase_==2&&check(true)&&!data_.publishForDevice(0,Ace6CpBackingBytes,true);}
 bool executionCheckAfterQuiescence(bool cp_completed,bool bus_halted,bool secure=false){
  if(phase_!=2||!cp_completed||!bus_halted||!data_.mapping()||
   data_.acquireDeviceWrites(0,data_.bytes())||sqe_bytes_!=sqe_.length-4||aqe_bytes_!=aqe_.length-4)return false;
  const auto *p=static_cast<const uint8_t *>(data_.mapping());uint32_t packet[12]={};
  if(secure?Ace6CpSecurePacket(packet):Ace6CpExecutionPacket(packet))return false;
  const unsigned command_bytes=secure?48:40,target=secure?12:10;
  uint32_t br=0,bv=0;memcpy(&br,p+0x2c000,4);memcpy(&bv,p+0x2c008,4);
  if(br!=target||bv>=A830_GPU_VA_RING_BYTES/4)return false;
  for(uint32_t n=0;n<Ace6CpBackingBytes;++n){
   if(Ace6CpExecutionMutable(n))continue;
   uint8_t want=0;
   if(n<sqe_bytes_)want=sqe_.bytes[n+4];
   else if(n>=0x1c000&&n-0x1c000<aqe_bytes_)want=aqe_.bytes[n-0x1c000+4];
   else if(n>=0x24000&&n<0x24000+command_bytes)want=reinterpret_cast<const uint8_t *>(packet)[n-0x24000];
   if(p[n]!=want)return false;
  }return true;
 }
 IOReturn publish(){
  if(phase_!=1||held_||!check())return kIOReturnNotReady;
  if(tables_.publishForDevice(0,table_bytes_,false)||data_.publishForDevice(0,Ace6CpBackingBytes,false))return retain(kIOReturnIOError);
  if(tables_.holdForDevice())return retain(kIOReturnIOError);held_=1;
  if(data_.holdForDevice())return retain(kIOReturnIOError);held_|=2;phase_=2;return kIOReturnSuccess;
 }
 bool memWriteArmCheck()const{
  if(phase_!=2||!data_.mapping())return false;
  const auto *p=static_cast<const uint8_t *>(data_.mapping());uint32_t prefix[12]={},br=0,fence=0,scratch=0;
  if(Ace6CpSecurePacket(prefix)||memcmp(p+0x24000,prefix,sizeof prefix))return false;
  for(unsigned n=sizeof prefix;n<0x8000;++n)if(p[0x24000+n])return false;
  memcpy(&br,p+0x2c000,4);memcpy(&fence,p+0x2c004,4);memcpy(&scratch,p+0x34000,4);
  return br==12&&!fence&&!scratch;
 }
 bool armMemWrite(){return phase_==2&&memWriteArmCheck();}
 bool armCoherence(){return phase_==2;}
 bool memWriteCheckAfterQuiescence(bool complete,bool halted,bool coherence=false){
  if(phase_!=2||!complete||!halted||!data_.mapping()||data_.acquireDeviceWrites(0,data_.bytes()))return false;
  return memWriteImage(coherence);
 }
 /* Snapshot only after the fixed CP fence and idle observation. This does
  * not grant stop/free permission and does not replace final acquisition. */
 bool nopBaselineAfterFixedIdle(bool completed,bool idle){
  return phase_==2&&completed&&idle&&data_.mapping()&&
   !data_.acquireDeviceWrites(0,data_.bytes())&&memWriteImage(false);
 }
 bool memWriteImage(bool coherence=false)const{
  if(phase_!=2||!data_.mapping())return false;
  const auto *p=static_cast<const uint8_t *>(data_.mapping());uint32_t packet[23]={},br=0,bv=0,fence=0,scratch=0;
  if(Ace6MemWriteExpected(packet))return false;
  memcpy(&br,p+0x2c000,4);memcpy(&fence,p+0x2c004,4);memcpy(&bv,p+0x2c008,4);memcpy(&scratch,p+0x34000,4);
  if(br!=(coherence?Ace6CoherenceFinalEnd:23)||bv>=8192||fence!=(coherence?10u:1u)||scratch!=Ace6MemWriteValue)return false;
  if(coherence){
   if(Ace6CoherenceCheckRing(reinterpret_cast<const volatile uint32_t *>(p+0x24000),8192))return false;
   const auto *s=reinterpret_cast<const volatile uint32_t *>(p+0x34000);
   for(unsigned n=0;n<1024;++n)if(s[n]!=Ace6CoherenceScratchWord(n))return false;
  }
  for(unsigned n=0;n<Ace6CpBackingBytes;++n){
   if((coherence?Ace6CoherenceMutableByte(n):Ace6MemWriteMutableByte(n))||(n>=0x30000&&n<0x31000)||
    (coherence&&n>=0x24000&&n<0x2c000))continue;
   uint8_t want=0;
   if(n<sqe_bytes_)want=sqe_.bytes[n+4];
   else if(n>=0x1c000&&n-0x1c000<aqe_bytes_)want=aqe_.bytes[n-0x1c000+4];
   else if(n>=0x24000&&n<0x24000+sizeof packet)want=reinterpret_cast<const uint8_t *>(packet)[n-0x24000];
   if(p[n]!=want)return false;
  }return true;
 }
 /* Before any CP start: table programming alone never permits device-memory
  * release. A future orchestrator must prove unmap/TLBI and master quiescence
  * before using finish; a failed fence/stop must retain this entire object. */
 IOReturn finish(bool mappings_cleared,bool masters_quiesced){
  if(phase_!=2||!mappings_cleared||!masters_quiesced)return kIOReturnBusy;
  return release();
 }
 IOReturn cancel(){if(phase_!=1||held_)return kIOReturnNotReady;if(!check())return retain(kIOReturnIOError);return release();}
 IOReturn failedDevice(){return retain(kIOReturnIOError);}
};
#endif
