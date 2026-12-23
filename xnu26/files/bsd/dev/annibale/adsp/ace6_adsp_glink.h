/* SPDX-License-Identifier: MIT */
#ifndef ACE6_ADSP_GLINK_H
#define ACE6_ADSP_GLINK_H

#include <stdbool.h>
#include <stdint.h>
#include <mach/vm_types.h>

#define ACE6_ADSP_QRTR_NODE 5u

bool ace6_adsp_glink_open(vm_offset_t smem, vm_offset_t ipcc, uint32_t desc,
    uint32_t tx, uint32_t tx_size, uint32_t rx, uint32_t rx_size);
bool ace6_adsp_glink_poll(void);
bool ace6_adsp_glink_watch(uint32_t *generation);
bool ace6_adsp_glink_qrtr_ready(void);
void ace6_adsp_glink_abort(void);
void ace6_adsp_glink_close_gpr(void);
void ace6_adsp_glink_close(void);
bool ace6_adsp_sysmon_stop(bool (*shutdown_ack)(void));

#endif
