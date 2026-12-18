// SPDX-License-Identifier: MIT
#pragma once
#include "NativeAdrenoABI.h"
#include "ClientCommandWindowPool.h"
// VM-owner thread only. Preserve board facts, expose only this session's live
// user window, and never disclose the adjacent private command image range.
static inline bool Ace6ClientDeviceInfo(const NativeAdrenoAbiDeviceInfo &facts,
 const Ace6ClientCommandWindowPool &pool,Ace6ClientCommandWindowPool::Lease lease,
 const void *task,const void *client,NativeAdrenoAbiDeviceInfo *out){
 if(!out)return false;
 auto info=facts;*out={};Ace6ClientCommandWindow window{};
 if(info.reserved||!info.chip_id||info.flags!=NativeAdrenoDeviceClientIova||
  !pool.admitting(lease,task)||!pool.boundTo(lease,task,client)||
  !pool.describe(lease,task,&window)||!Ace6ClientCommandWindowValid(window))return false;
 info.va_start=window.user_start;info.va_size=window.bytes;*out=info;return true;
}
