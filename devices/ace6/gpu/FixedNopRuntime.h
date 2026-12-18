/* SPDX-License-Identifier: MIT */
#ifndef ACE6_FIXED_NOP_RUNTIME_H
#define ACE6_FIXED_NOP_RUNTIME_H
#include <stdint.h>
typedef struct {
 void *cookie;int (*owner)(void *);int (*masters_stopped)(void *);
 int (*roots_cleared)(void *);int (*resident)(void *);int (*cp_stopped)(void *);
} Ace6FixedNopRuntimeOps;
#ifdef __cplusplus
extern "C" {
#endif
#ifdef HAKIOS_ACE6_GPU_NATIVE_CLIENT
int hakios_ace6_gpu_client_fixed_profile(void);
int hakios_ace6_gpu_client_fill_profile(void);
int hakios_ace6_gpu_client_copy_profile(void);
int hakios_ace6_gpu_client_render_profile(void);
int hakios_ace6_gpu_client_automatic_profile(void);
int hakios_ace6_gpu_client_wide_profile(void);
int hakios_ace6_gpu_client_exit_profile(void);
int hakios_ace6_gpu_client_write_profile(void);
int hakios_ace6_gpu_client_cross_profile(void);
int hakios_ace6_gpu_client_repeat_profile(void);
static inline int Ace6WideAutomaticProfile(void){return hakios_ace6_gpu_client_automatic_profile()&&hakios_ace6_gpu_client_wide_profile();}
static inline int Ace6AutomaticProfile(void){return hakios_ace6_gpu_client_automatic_profile();}
static inline int Ace6TurnipRenderProfile(void){return hakios_ace6_gpu_client_render_profile();}
static inline int Ace6TurnipCopyProfile(void){return hakios_ace6_gpu_client_copy_profile();}
static inline int Ace6TurnipFillProfile(void){return hakios_ace6_gpu_client_fill_profile();}
static inline int Ace6FixedNopProfile(void){return hakios_ace6_gpu_client_fixed_profile();}
static inline int Ace6FixedWriteProfile(void){return hakios_ace6_gpu_client_write_profile();}
static inline int Ace6FixedCrossProfile(void){return hakios_ace6_gpu_client_cross_profile();}
static inline int Ace6FixedRepeatProfile(void){return hakios_ace6_gpu_client_repeat_profile();}
#else
static inline int Ace6WideAutomaticProfile(void){return 0;}
static inline int Ace6AutomaticProfile(void){return 0;}
static inline int Ace6TurnipRenderProfile(void){return 0;}
static inline int Ace6TurnipCopyProfile(void){return 0;}
static inline int Ace6TurnipFillProfile(void){return 0;}
static inline int Ace6FixedNopProfile(void){return 0;}
static inline int Ace6FixedWriteProfile(void){return 0;}
static inline int Ace6FixedCrossProfile(void){return 0;}
static inline int Ace6FixedRepeatProfile(void){return 0;}
#endif
int hakios_ace6_gpu_fixed_prepare(const Ace6FixedNopRuntimeOps *);
int hakios_ace6_gpu_fixed_work(void);
int hakios_ace6_gpu_cp_commands_idle(void);
int hakios_ace6_gpu_fixed_retire(void);
void hakios_ace6_gpu_fixed_report(void);
int hakios_ace6_gpu_fill_diagnostic(unsigned,uint32_t [4]);
#ifdef __cplusplus
}
#endif
#endif
