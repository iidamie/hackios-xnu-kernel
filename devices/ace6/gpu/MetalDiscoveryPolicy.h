// SPDX-License-Identifier: MIT
#pragma once
#include <cstring>
static inline bool Ace6MetalBootToken(const char *args,const char *token) {
 if(!args)return false;
 const size_t length=std::strlen(token);
 for(const char *p=args;*p;){while(*p==' ')++p;const char *end=std::strchr(p,' ');
  const size_t bytes=end?size_t(end-p):std::strlen(p);
  if(bytes==length&&!std::memcmp(p,token,length))return true;
  if(!end)break;p=end+1;
 }return false;
}
static inline bool Ace6DesktopMetalEnabled(const char *args,const char *process) {
 return process&&!std::strcmp(process,"backboardd")&&
        (Ace6MetalBootToken(args,"ace6_metal_discovery=1")||
         Ace6MetalBootToken(args,"ace6_metal_discovery=3"))&&
        Ace6MetalBootToken(args,"ace6_desktop_metal=1")&&
        Ace6MetalBootToken(args,"ace6_gpu_client=18");
}
static inline bool Ace6MetalDiscoveryEnabled(const char *args,const char *process) {
 if(Ace6MetalBootToken(args,"ace6_metal_discovery=3"))
  return Ace6DesktopMetalEnabled(args,process);
 if(process&&Ace6MetalBootToken(args,"ace6_metal_discovery=2"))
  return !std::strcmp(process,"ace6-metal-system-probe")&&
         Ace6MetalBootToken(args,"ace6_gpu_client=18");
 if(!process||!Ace6MetalBootToken(args,"ace6_metal_discovery=1"))return false;
 if(Ace6MetalBootToken(args,"ace6_desktop_metal=1"))return Ace6DesktopMetalEnabled(args,process);
 // The compute probe execs the original Metal probe under its saved name.
 return !std::strcmp(process,"ace6-metal-system-probe")||
        !std::strcmp(process,"ace6-metal-system-baseline-probe");
}
