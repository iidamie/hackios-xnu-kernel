/* SPDX-License-Identifier: MIT */
#ifndef ACE6_EXACT_ZAP_WINDOW_H
#define ACE6_EXACT_ZAP_WINDOW_H
#include <stdint.h>
typedef struct {
 uint32_t phase,step,code,allocated,expanded,mapped,unmapped,freed,stores,flushes;
 uint32_t va_lo,va_hi,pte_lo,pte_hi;
 uint32_t before_lo[4],before_hi[4],live_lo[4],live_hi[4],after_lo[4],after_hi[4];
 uint64_t va,expected,before[4],live[4],after[4];
} Ace6ExactZapReport;
#ifdef __cplusplus
extern "C" {
#endif
/* Fixed PA 0x9b09a000, length 4096, WC RW/NX. No caller-supplied physical
 * address, PTE pointer or protection bits. One lease per boot. */
int hakios_ace6_zap_window_open(uint64_t *);
int hakios_ace6_zap_window_close(void);
int hakios_ace6_zap_window_can_return(void);
int hakios_ace6_zap_window_prepare_return(void);
const Ace6ExactZapReport *hakios_ace6_zap_window_report(void);
#ifdef __cplusplus
}
#endif
#endif
