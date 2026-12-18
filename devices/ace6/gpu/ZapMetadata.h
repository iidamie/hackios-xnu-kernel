/* SPDX-License-Identifier: MIT */
#pragma once
#include "NativeAdrenoMemory.h"
#include "NativeAdrenoFirmware.h"
#include "A830Zap.h"
#include "generated/Ace6GpuFirmwarePins.h"
#include <string.h>
/* Private, currently unbound native16 metadata owner. A 4 KiB TZ payload
 * owns an entire 16 KiB native allocation; no neighbouring allocation shares
 * a potentially XPU-protected page. All mappings become WC before filling,
 * the whole page is published and pinned before PAS. No CPU read or write
 * occurs after sealForPas until successful AUTH and SHUTDOWN are supplied.
 * Neither an error nor a destructor frees uncertain TZ-owned memory.
 */
class Ace6ZapMetadata final {
 NativeAdrenoMemory memory_;
 A830ZapImage image_{};
 uint32_t phase_=0; /* 0 empty, 1 prepared, 2 handed to PAS, 3 released, 4 retained */
 uint64_t physical_=0;
 IOReturn retain(IOReturn rc){phase_=4;memory_.quarantine();return rc;}
 IOReturn release(){
  if(memory_.deviceReferences()&&memory_.retireAfterQuiescence())return retain(kIOReturnIOError);
  const IOReturn rc=memory_.release();if(rc)return retain(rc);
  physical_=0;phase_=3;return kIOReturnSuccess;
 }
public:
 IOReturn prepare(const uint8_t *bytes,size_t length){
  if(phase_||memory_.backed())return kIOReturnBusy;
  const NativeAdrenoFirmwareRules rules={ACE6_GPU_FW_ZAP_BYTES,ACE6_GPU_FW_ZAP_SHA256};
  NativeAdrenoFirmwareView view{};
  IOReturn rc=NativeAdrenoFirmware::validate(bytes,length,&rules,&view);if(rc)return rc;
  rc=A830Zap::parseMdt(view.bytes,view.length,&image_);if(rc)return rc;
  if(image_.metadata_bytes!=4044||image_.span!=4096||image_.loads!=1||!image_.relocatable)return kIOReturnUnsupported;
  rc=memory_.allocate(16384,36,true,16384);if(rc){if(memory_.backed())return retain(rc);return rc;}
  if(!memory_.mapping()||memory_.spanCount()!=1||memory_.backingBytes()!=16384||
   memory_.spans()[0].bytes!=16384||(memory_.spans()[0].physical&16383))return retain(kIOReturnUnsupported);
  rc=memory_.makeWriteCombined();if(rc)return retain(rc);
  size_t built=0;rc=A830Zap::buildMetadata(image_,static_cast<uint8_t *>(memory_.mapping()),16384,&built);
  if(rc||built!=image_.metadata_bytes)return retain(kIOReturnBadArgument);
  /* buildMetadata zeroes the full native page, including the 12 KiB outside
   * the payload page. This happens before any PAS instruction is possible. */
  rc=memory_.holdForDevice();if(rc)return retain(rc);
  rc=memory_.publishForDevice(0,16384,false);if(rc)return retain(rc);
  physical_=memory_.spans()[0].physical;phase_=1;return kIOReturnSuccess;
 }
 uint64_t physical()const{return phase_==1||phase_==2?physical_:0;}
 uint32_t phase()const{return phase_;}
 bool backed()const{return memory_.backed();}
 bool canReturn()const{return (phase_==0||phase_==3)&&!memory_.backed();}
 /* Inspection is deliberately unavailable after PAS may protect the page. */
 const uint8_t *preparedBytes()const{return phase_==1?static_cast<const uint8_t *>(memory_.mapping()):nullptr;}
 const A830ZapImage *image()const{return phase_==1?&image_:nullptr;}
 IOReturn cancel(){return phase_==1?release():kIOReturnNotReady;}
 IOReturn sealForPas(){if(phase_!=1||!physical_||memory_.deviceReferences()!=1)return kIOReturnNotReady;phase_=2;return kIOReturnSuccess;}
 IOReturn failedPas(){if(phase_!=2)return kIOReturnNotReady;return retain(kIOReturnIOError);}
 IOReturn releaseAfterPasShutdown(const Sm8750SmcResult &auth,const Sm8750SmcResult &stop){
  /* PIL shutdown command 6, one PAS13 argument. The future SCM gate must
   * prove the original request arguments and serialize the entire session.
   * This memory helper alone does not qualify that transport or shutdown. */
  if(phase_!=2)return kIOReturnNotReady;
  if(auth.fid!=SM8750_SCM_PAS_AUTH_AND_RESET||auth.status!=Sm8750ScmOk||auth.x0||(uint32_t)auth.x1||
   stop.fid!=SM8750_SCM_FID(0,Sm8750ScmSvcPil,6)||stop.status!=Sm8750ScmOk||stop.x0||(uint32_t)stop.x1)return retain(kIOReturnIOError);
  return release();
 }
};
