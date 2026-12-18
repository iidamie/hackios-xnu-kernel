// SPDX-License-Identifier: MIT
#pragma once
#include <Availability.h>
#include <cstdio>
#if __IPHONE_OS_VERSION_MIN_REQUIRED >= 260000
#define ACE6_SYSTEM_METAL_PLUGIN_NAME "HakiosMetal"
#define ACE6_SYSTEM_METAL_PLUGIN_PATH "/hakios/lib/HakiosMetal.bundle/NativeAdrenoMetal"
#define ACE6_SYSTEM_METAL_EXTENSION_PATH "/System/Library/Extensions/HakiosMetal.bundle/NativeAdrenoMetal"
#else
#define ACE6_SYSTEM_METAL_PLUGIN_NAME "NativeAdrenoMetal"
#define ACE6_SYSTEM_METAL_PLUGIN_PATH "/redwood/lib/NativeAdrenoMetal.bundle/NativeAdrenoMetal"
#endif
// No manual plugin load or device registration: the framework must load the
// bundle named by IOAcceleratorES and call its initWithAcceleratorPort:.
static void *ace6_metal_bundle;
static uint64_t ace6_metal_registry;
static uint64_t ace6_system_registry(){
 io_service_t service=IOServiceGetMatchingService(0,IOServiceMatching("IOAcceleratorES"));
 if(!service)return 0;
 uint64_t registry=0;IORegistryEntryGetRegistryEntryID(service,&registry);
 CFTypeRef name=IORegistryEntryCreateCFProperty(service,CFSTR("MetalPluginName"),nullptr,0);
 CFTypeRef cls=IORegistryEntryCreateCFProperty(service,CFSTR("MetalPluginClassName"),nullptr,0);
 const bool valid=name&&cls&&CFEqual(name,CFSTR(ACE6_SYSTEM_METAL_PLUGIN_NAME))&&CFEqual(cls,CFSTR("NativeAdrenoMetalDevice"));
 if(name)CFRelease(name);if(cls)CFRelease(cls);IOObjectRelease(service);
 return valid?registry:0;
}
static bool ace6_system_metal_record(){
 auto registry=ace6_metal_bundle?reinterpret_cast<uint64_t(*)()>(dlsym(ace6_metal_bundle,"ace6_metal_discovery_registry")):nullptr;
 auto opens=ace6_metal_bundle?reinterpret_cast<unsigned(*)()>(dlsym(ace6_metal_bundle,"ace6_metal_discovery_opens")):nullptr;
 const bool valid=registry&&opens&&opens()==1&&registry()==ace6_metal_registry&&ace6_metal_registry;
 std::printf("ACE6 SYSTEM METAL DISCOVERY registry=%llu plugin-registry=%llu opens=%u framework-default=%u manual-register=0 manual-load=0\n",
  (unsigned long long)ace6_metal_registry,(unsigned long long)(registry?registry():0),opens?opens():0,unsigned(valid));
 return valid;
}
static id<MTLDevice> ace6_system_metal_device(){
 ace6_metal_registry=ace6_system_registry();
 if(!ace6_metal_registry){std::fputs("ACE6 SYSTEM METAL ACCELERATOR result=missing-properties\n",stderr);return nil;}
 std::puts("ACE6 SYSTEM METAL CALL MTLCreateSystemDefaultDevice");
 id<MTLDevice> device=MTLCreateSystemDefaultDevice();
 // RTLD_NOLOAD is intentionally used only after Metal's call has returned.
 ace6_metal_bundle=dlopen(ACE6_SYSTEM_METAL_PLUGIN_PATH,RTLD_NOW|RTLD_NOLOAD);
#ifdef ACE6_SYSTEM_METAL_EXTENSION_PATH
 if(!ace6_metal_bundle)
  ace6_metal_bundle=dlopen(ACE6_SYSTEM_METAL_EXTENSION_PATH,RTLD_NOW|RTLD_NOLOAD);
#endif
 if(!ace6_metal_bundle)
  std::fprintf(stderr,"ACE6 SYSTEM METAL BUNDLE result=unloaded detail=%s\n",dlerror());
 const bool found=ace6_system_metal_record();
 if(!device||device.registryID!=ace6_metal_registry||!found)return nil;
 if(MTLCreateSystemDefaultDevice()!=device)return nil;
 return device;
}
[[maybe_unused]] static const void *ace6_system_fixture_air(size_t *bytes){
 auto f=ace6_metal_bundle?reinterpret_cast<const void *(*)(size_t *)>(dlsym(ace6_metal_bundle,"nmb_fixture_air")):nullptr;
 return f?f(bytes):nullptr;
}
[[maybe_unused]] static id ace6_system_air_library(const void *bytes,size_t length){
 auto f=ace6_metal_bundle?reinterpret_cast<id(*)(const void *,size_t)>(dlsym(ace6_metal_bundle,"native_bridge_metal_library_with_air")):nullptr;
 return f?f(bytes,length):nil;
}
[[maybe_unused]] static uint64_t ace6_system_first_problem(char *out,size_t bytes){
 auto f=ace6_metal_bundle?reinterpret_cast<uint64_t(*)(char *,size_t)>(dlsym(ace6_metal_bundle,"native_bridge_metal_first_problem")):nullptr;
 auto missing=ace6_metal_bundle?reinterpret_cast<unsigned(*)()>(dlsym(ace6_metal_bundle,"ace6_metal_discovery_missing")):nullptr;
 if(!f||!missing){if(bytes)std::snprintf(out,bytes,"diagnostic entrypoint missing");return UINT64_MAX;}
 if(missing()){if(bytes)std::snprintf(out,bytes,"unimplemented Metal calls=%u",missing());return UINT64_MAX;}
 // The pinned API's total includes benign capability/priority/cache notes.
 // Its text reports substantive problems; missing calls are checked above.
 return f(out,bytes);
}
