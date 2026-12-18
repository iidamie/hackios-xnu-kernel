// SPDX-License-Identifier: MIT
#pragma once
#include "NativeAdrenoABI.h"
struct Ace6LeasedSubmitRetryReport {uint32_t attempts=0,busy=0;};
// Busy is the only repeatable result. A success or any other error ends the
// attempt; an uncertain publication is never submitted a second time.
template<class Submit,class Pause>
static IOReturn Ace6LeasedSubmitWithRetry(const NativeAdrenoAbiSubmit &request,
 NativeAdrenoAbiSubmitReply &reply,Submit submit,Pause pause,uint32_t limit,
 Ace6LeasedSubmitRetryReport &report){
 report={};reply={};
 if(!limit||limit>256)return kIOReturnBadArgument;
 for(uint32_t n=0;n<limit;++n){
  NativeAdrenoAbiSubmitReply candidate{};++report.attempts;
  const IOReturn status=submit(request,candidate);
  if(!status){if(!candidate.fence||candidate.fence>UINT32_MAX)return kIOReturnNotReady;reply=candidate;return 0;}
  if(status!=kIOReturnBusy)return status;
  ++report.busy;
  if(n+1<limit&&pause())return kIOReturnTimeout;
 }
 return kIOReturnTimeout;
}
