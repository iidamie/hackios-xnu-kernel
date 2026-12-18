/* SPDX-License-Identifier: MIT */
/* Included before IOMobileFramebuffer. Every CPU framebuffer writer holds
 * the existing framebuffer fLock and checks this state under that same lock. */
#include "DisplayLease.h"
#include <IOKit/IODeviceMemory.h>
class IOMobileFramebuffer;
static IOMobileFramebuffer *Ace6DisplayOwner;
static Ace6ScanoutLease Ace6DisplayLease;
static uint32_t *Ace6DisplayBackup;
static IODeviceMemory *Ace6DisplayMemory;
static void *Ace6DisplayBorrower;
static bool Ace6DisplayEnabled;
/* Evidence only, protected by the same fLock. Preserve successful acquisition
 * facts until retirement; the console and BSD log rings may drop early lines.
 * This record never decides ownership, DMA retirement or memory release. */
static struct {
 Ace6ScanoutLease::Mode mode;
 uint64_t sequence,backup_hash,import_sequence,import_offset,import_bytes;
 unsigned import_successes,first_imports;
} Ace6DisplayRecord;
