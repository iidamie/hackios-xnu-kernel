/* SPDX-License-Identifier: MIT */
#ifndef ACE6_RAM_HANDOFF_H
#define ACE6_RAM_HANDOFF_H

#define ACE6_RAM_HANDOFF_MAGIC 0x36324341u /* AC26 */
#define ACE6_RAM_PAYLOAD_BASE  0xC0000000ULL
#define ACE6_RAM_PAYLOAD_SIZE  0x04000000ULL
#ifdef ACE6_RAMBOOT_EXPANDED
#define ACE6_RAM_WINDOW_BASE   0x8C0000000ULL
#define ACE6_RAM_WINDOW_SIZE   0x230000000ULL
#else
#define ACE6_RAM_WINDOW_BASE   0x900000000ULL
#define ACE6_RAM_WINDOW_SIZE   0x180000000ULL
#endif
#define ACE6_RAM_ROOT_OFFSET   0x08000000ULL
#define ACE6_RAM_ROOT_RESERVE  0x40000000ULL
#define ACE6_RAM_ROOT_LIMIT    (ACE6_RAM_WINDOW_SIZE - ACE6_RAM_ROOT_OFFSET - ACE6_RAM_ROOT_RESERVE)

/* The firmware retains these pages and stops USB before StartImage. */
struct ace6_ram_handoff {
	unsigned int magic;
	unsigned int size;
	unsigned long long payload_bytes;
	void (*report_log)(const void *data, unsigned long long bytes);
	unsigned long long root_bytes;
};

#endif
