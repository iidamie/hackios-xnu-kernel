/* SPDX-License-Identifier: MIT */
#ifndef ACE6_DISPLAY_CLIENT_WIRE_H
#define ACE6_DISPLAY_CLIENT_WIRE_H
#include <stdint.h>
/* Device-local diagnostic extension, outside the unchanged native v2 ABI.
 * Acquire uses the already-authenticated GPU connection; kernel captures the
 * task and returns its single noncacheable map. No physical address is public.
 * It leases the firmware scanout; it is not a desktop swap/vblank protocol. */
enum {Ace6DisplayMethodAcquire=0x7100,Ace6DisplayClientVersion=1,Ace6DisplayBGRX8888=1};
struct Ace6DisplayClientInfo {
 uint32_t version,format;uint64_t sequence,address,bytes,visible_bytes;
 uint32_t width,height,stride,reserved;
};
static_assert(sizeof(Ace6DisplayClientInfo)==56,"Ace6 private display wire");
#endif
