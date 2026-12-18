/* SPDX-License-Identifier: MIT */
#pragma once
/* Ace 6 board input probe, also used by the V67/V68 RAM builds. */
#include <stddef.h>
#include <stdint.h>
#include "Sm8750CmdDb.h"
#include "Sm8750SocInfo.h"

#define ACE6_GPU_WINDOW_CMD_DB {0x81c60000ULL, Sm8750CmdDbBytes}
#define ACE6_GPU_WINDOW_SMEM {0x81d00000ULL, Sm8750SmemBytes}
#define ACE6_GPU_SOC_ID 618u
typedef struct { uint64_t physical, bytes; } Ace6GpuInputWindow;
typedef struct {
    void *cookie;
    uintptr_t (*map)(void *, uint64_t, uint64_t);
    void (*unmap)(void *, uintptr_t, uint64_t);
    int (*read32)(void *, uintptr_t, uint32_t *);
    void (*phase)(void *, unsigned);
} Ace6GpuInputOps;
typedef struct {
    int copy_status, resources_status;
    Sm8750SocInfoStatus soc_status;
    Sm8750SocInfo soc;
    Sm8750RpmhResources resources;
    uint32_t maps, unmaps, reads, refused, io_failed, last_offset;
    unsigned passed;
} Ace6GpuInputReport;
typedef struct {
    const Ace6GpuInputOps *ops;
    Ace6GpuInputReport *report;
    uintptr_t address;
    uint32_t bytes;
    unsigned smem;
} Ace6GpuInputReader;

static int Ace6GpuInputRead32(void *cookie, uint32_t offset, uint32_t *value)
{
    Ace6GpuInputReader *r = cookie;
    Ace6GpuInputReport *out = r->report;
    out->last_offset = offset;
    if (!value || !r->address || (offset & 3) || r->bytes < 4 || offset > r->bytes - 4 ||
        out->reads >= 200000 ||
        (r->smem && !((offset >= Sm8750SmemGlobalStart && offset <= Sm8750SmemGlobalEnd - 4) ||
                     (offset >= Sm8750SmemTocOffset && offset <= Sm8750SmemBytes - 4)))) {
        out->refused++;
        return -1;
    }
    out->reads++;
    if (r->ops->read32(r->ops->cookie, r->address + offset, value)) {
        out->io_failed++;
        return -1;
    }
    return 0;
}

static uint32_t Ace6GpuCmdRead32(void *cookie, uint32_t offset)
{
    uint32_t value = 0xffffffffu;
    (void)Ace6GpuInputRead32(cookie, offset, &value);
    return value;
}

static void Ace6GpuInputRun(const Ace6GpuInputOps *ops, Sm8750CmdDb *snapshot,
                            Ace6GpuInputReport *out)
{
    static const Ace6GpuInputWindow cmd = ACE6_GPU_WINDOW_CMD_DB;
    static const Ace6GpuInputWindow smem = ACE6_GPU_WINDOW_SMEM;
    *out = (Ace6GpuInputReport){0};
    out->copy_status = Sm8750RpmhArgument;
    out->resources_status = Sm8750RpmhArgument;
    out->soc_status = Sm8750SocInfoArgument;
    if (!ops || !snapshot || !ops->map || !ops->unmap || !ops->read32) return;
    Ace6GpuInputReader reader = {ops, out, 0, (uint32_t)cmd.bytes, 0};
    if (ops->phase) ops->phase(ops->cookie, 1);
    reader.address = ops->map(ops->cookie, cmd.physical, cmd.bytes);
    if (reader.address) {
        out->maps++;
        Sm8750CmdDbIo db = {&reader, Ace6GpuCmdRead32};
        out->copy_status = Sm8750CmdDbCopy(&db, snapshot);
        if (!out->copy_status && !out->io_failed && !out->refused)
            out->resources_status = Sm8750RpmhResourcesParse(snapshot, &out->resources);
        ops->unmap(ops->cookie, reader.address, cmd.bytes);
        out->unmaps++;
    }
    if (ops->phase) ops->phase(ops->cookie, 2);
    reader.address = ops->map(ops->cookie, smem.physical, smem.bytes);
    reader.bytes = (uint32_t)smem.bytes;
    reader.smem = 1;
    if (reader.address) {
        out->maps++;
        Sm8750SocInfoIo soc = {&reader, Ace6GpuInputRead32};
        out->soc_status = Sm8750SocInfoRead(&soc, &out->soc);
        ops->unmap(ops->cookie, reader.address, smem.bytes);
        out->unmaps++;
    }
    out->passed = !out->copy_status && !out->resources_status && !out->soc_status &&
                  out->soc.id == ACE6_GPU_SOC_ID && out->maps == 2 && out->unmaps == 2 &&
                  !out->refused && !out->io_failed;
    if (ops->phase) ops->phase(ops->cookie, 3);
}
