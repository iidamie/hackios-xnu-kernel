/* SPDX-License-Identifier: MIT */
/* Compile-only target entry; not installed or invoked on the phone. */
#include "NativeClientSession.h"
extern "C" IOReturn ace6_native_command_target_probe(void *task,
 Ace6NativeClientSession *session,const Ace6NativeClientEnvironment *env,
 NativeAdrenoRing *ring,const NativeAdrenoAbiSubmit *request,
 NativeAdrenoAbiSubmitReply *reply){
 if(!task||!session||!env||!ring||!request||!reply)return kIOReturnBadArgument;
 IOReturn status=session->open(task,*env,0x800000,0x800000,ring);
 if(!status)status=session->call(task,NativeAdrenoMethodSubmit,request,sizeof(*request),reply,sizeof(*reply));
 return status;
}
