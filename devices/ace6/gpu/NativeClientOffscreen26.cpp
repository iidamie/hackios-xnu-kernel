/* SPDX-License-Identifier: MIT */
#include "DisplayLease.h"

/* Common's software framebuffer owns scanout throughout this profile. */
extern "C" int Ace6DisplayLeaseBegin(void *, Ace6DisplayLeaseInfo *) { return -1; }
extern "C" int Ace6DisplayLeaseImport(void *, uint64_t, uint64_t, uint64_t) { return -1; }
extern "C" int Ace6DisplayLeaseSubmit(void *, uint64_t, uint64_t) { return -1; }
extern "C" int Ace6DisplayLeaseComplete(void *, uint64_t, uint64_t, int) { return -1; }
extern "C" int Ace6DisplayLeaseUnimport(void *, uint64_t, int) { return -1; }
extern "C" int Ace6DisplayLeaseOwned(void *, uint64_t) { return 0; }
extern "C" int Ace6DisplayLeaseEnd(void *, uint64_t, int, int) { return -1; }
