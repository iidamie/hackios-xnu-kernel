/* SPDX-License-Identifier: MIT */
#ifndef ACE6_NATIVE_CLIENT_IOKIT_H
#define ACE6_NATIVE_CLIENT_IOKIT_H
#include "NativeAdrenoVm.h"
#include "NativeAdrenoRing.h"
#include "NativeAdrenoABI.h"
/* Private one-shot diagnostic publication. The existing VM owner thread calls
 * start/pump/stop while its live-root/stream leases remain held. No new worker
 * is created. Call stop until success, pumping accepted work between Busy
 * answers. Uncertain channel/VM/view ownership blocks return, never retries
 * a failed mutation. Single active connection owns the diagnostic window. */
class Ace6TurnipSubmitCapture;
class Ace6LeasedCommandRoute;
struct Ace6NativeClientIokitPlatform {void *cookie;NativeAdrenoVm *(*live_vm)(void *);const NativeAdrenoAbiDeviceInfo *device_info=nullptr;Ace6TurnipSubmitCapture *capture=nullptr;bool leased_admission_probe=false;Ace6LeasedCommandRoute *leased_route=nullptr;bool leased_clients=false;bool leased_gpu=false;};
/* Kernel-only proofs, called on the publishing worker. The caller retains
 * the ring, matching VM/fence source and CP resources through stop acknowledgement. */
struct Ace6NativeClientCommandProofs {
 void *cookie;int (*running)(void *);int (*stopped)(void *);
 int (*completed)(void *)=nullptr;
 int (*idle)(void *)=nullptr;
 int (*available)(void *)=nullptr;
};
class Ace6FrozenNopIb;
extern "C" IOReturn ace6_native_client_iokit_start_fixed_nop(const Ace6NativeClientIokitPlatform *,NativeAdrenoRing *,const Ace6NativeClientCommandProofs *,Ace6FrozenNopIb *);
extern "C" IOReturn ace6_native_client_iokit_fixed_nop_retired(void);
struct Ace6NativeClientIokitReport {
 uint32_t published,closing,finished,lost,opens,closes,map_calls,map_denied,maps_revoked,views_created,views_closed,task_holds,task_drops,channel_state,active,deaths,write_verified,device_info_queries,bo_allocs,bo_maps,bo_frees,submit_attempts;
 uint32_t bo_imports=0;
 uint32_t leased_opens=0,leased_closes=0,leased_active=0,leased_peak=0,leased_queries=0,leased_deaths=0;
 uint32_t leased_submits=0,leased_completed=0,leased_busy=0,leased_queues_retired=0,leased_held=0,leased_retired=0;
};
extern "C" IOReturn ace6_native_client_iokit_start(const Ace6NativeClientIokitPlatform *);
extern "C" IOReturn ace6_native_client_iokit_start_commands(const Ace6NativeClientIokitPlatform *,NativeAdrenoRing *,const Ace6NativeClientCommandProofs *);
extern "C" IOReturn ace6_native_client_iokit_commands_stopped(void);
/* Called before the CP stack ring goes out of scope, also on failure. */
extern "C" IOReturn ace6_native_client_iokit_cp_scope_end(void);
/* Platform bridge: uses the currently attached native VM owner, never a VM
 * supplied by userspace. Attach precedes CP start; stop ack precedes detach. */
extern "C" IOReturn ace6_native_vm_start_commands(NativeAdrenoRing *,const Ace6NativeClientCommandProofs *);
extern "C" IOReturn ace6_native_client_iokit_pump(uint32_t wait_us);
extern "C" IOReturn ace6_native_client_iokit_stop(void);
extern "C" int ace6_native_client_iokit_can_return(void);
extern "C" int ace6_native_client_iokit_report(Ace6NativeClientIokitReport *);
#endif
