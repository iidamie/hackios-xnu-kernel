/* SPDX-License-Identifier: MIT */
#ifndef HAKIOS_GIC_V3_SPI_STATE_H
#define HAKIOS_GIC_V3_SPI_STATE_H
#include <stdint.h>
/* Raw per-line GIC distributor state. No synthesised success/readback bits. */
struct gic_v3_spi_state {
    uint32_t intid,group,modifier,enabled,pending,active,config,priority,owned;
    uint64_t router;
};
#endif
