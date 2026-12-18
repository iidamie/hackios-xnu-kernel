#include "Ace6DeviceInfo.h"
int main(){
 {SessionPeer s;s.start();auto env=s.env();auto info=Ace6DiagnosticDeviceInfo();env.device_info=&info;CHECK(!s.session.open(s.task,env,0x800000,0x800000));
  NativeAdrenoAbiDeviceInfo out{};CHECK(!s.session.call(s.task,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&out,sizeof(out)));
  CHECK(out.chip_id==0x44050001&&out.gmem_bytes==0xc00000&&out.gmem_base==0x4000000&&out.uche_trap_base==0x1fffffffff000ULL&&out.va_start==0x800000&&out.va_size==0x800000&&out.highest_bank_bit==16&&out.ubwc_swizzle==6&&out.macrotile_mode==1&&out.ubwc_version==5&&out.flags==NativeAdrenoDeviceClientIova&&!out.reserved);
  info.chip_id=0;NativeAdrenoAbiDeviceInfo again{};CHECK(!s.session.call(s.task,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&again,sizeof(again))&&!memcmp(&out,&again,sizeof(out)));
  CHECK(s.session.call(reinterpret_cast<void *>(3),NativeAdrenoMethodGetDeviceInfo,nullptr,0,&again,sizeof(again))==kIOReturnNotPermitted);
  CHECK(s.session.call(s.task,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&again,sizeof(again)-1)==kIOReturnBadArgument);
  CHECK(s.session.call(s.task,NativeAdrenoMethodSubmit,nullptr,0,nullptr,0)==kIOReturnUnsupported);
  CHECK(!s.session.shutdown());s.finish();}
 for(unsigned fault=0;fault<5;++fault){SessionPeer s;s.start();auto env=s.env();auto info=Ace6DiagnosticDeviceInfo();if(fault==0)info.reserved=1;if(fault==1)info.chip_id=0;if(fault==2)info.va_start+=4096;if(fault==3)info.va_size+=4096;if(fault==4)info.flags|=NativeAdrenoDeviceCachedCoherent;env.device_info=&info;
  CHECK(s.session.open(s.task,env,0x800000,0x800000)==kIOReturnBadArgument&&!s.held);CHECK(!s.session.shutdown());s.finish();}
 {SessionPeer s;s.start();CHECK(!s.open());NativeAdrenoAbiDeviceInfo out{};CHECK(s.session.call(s.task,NativeAdrenoMethodGetDeviceInfo,nullptr,0,&out,sizeof(out))==kIOReturnUnsupported);CHECK(!s.session.shutdown());s.finish();}
 puts("PASS: actual native16 session DeviceInfo opt-in, board-pinned A830/UBWC facts and exact mounted VA, immutable kernel snapshot, foreign/size/invalid/coherent-flag refusals; default diagnostic still refuses query and all GPU submits; no hardware");
}
