/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_CLIENT_BOOT_H
#define ACE6_NATIVE_CLIENT_BOOT_H
#ifdef __cplusplus
extern "C" {
#endif
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
int hakios_ace6_gpu_client_bootstrap(void);
int hakios_ace6_gpu_client_profile(void);
int hakios_ace6_gpu_client_enum_profile(void);
int hakios_ace6_gpu_client_device_profile(void);
int hakios_ace6_gpu_client_wide_profile(void);
int hakios_ace6_gpu_client_capture_profile(void);
int hakios_ace6_gpu_client_backing_profile(void);
unsigned hakios_ace6_gpu_client_capture_limit(void);
int hakios_ace6_gpu_client_render_profile(void);
int hakios_ace6_gpu_client_automatic_profile(void);
int hakios_ace6_gpu_client_fixed_profile(void);
int hakios_ace6_gpu_client_write_profile(void);
int hakios_ace6_gpu_client_cross_profile(void);
int hakios_ace6_gpu_client_repeat_profile(void);
int hakios_ace6_gpu_client_stop_requested(void);
int hakios_ace6_gpu_client_prepare_return(void);
int hakios_ace6_gpu_client_can_return(void);
int hakios_ace6_gpu_client_timed_return_ready(void);
#else
static __attribute__((unused)) inline int hakios_ace6_gpu_client_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_enum_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_device_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_wide_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_capture_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_backing_profile(void){return 0;}
static __attribute__((unused)) inline unsigned hakios_ace6_gpu_client_capture_limit(void){return 262144;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_render_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_fixed_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_write_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_cross_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_repeat_profile(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_stop_requested(void){return 0;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_prepare_return(void){return 1;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_can_return(void){return 1;}
static __attribute__((unused)) inline int hakios_ace6_gpu_client_timed_return_ready(void){return 1;}
#endif
#ifdef __cplusplus
}
#endif
#endif
