/* SPDX-License-Identifier: MIT */
#include "Ace6Sn28Auth.h"
#include "Sm8750SocInfo.h"

static int
sn28_auth_smem_read(void *context, uint32_t offset, uint32_t *value)
{
    const vm_offset_t *mapping = context;
    *value = *(const volatile uint32_t *)(*mapping + offset);
    return 0;
}

static bool
sn28_auth_write(void *context, uint8_t reg, const uint8_t *bytes, unsigned count)
{
    struct ace6_hub_i2c *geni = context;
    return !hakios_geni_i2c_write_reg(&geni->i2c, XgAddress, reg, bytes, count);
}

static bool
sn28_auth_read(void *context, uint8_t reg, uint8_t *bytes, unsigned count)
{
    return xg_geni_read(context, reg, bytes, count) == XgOk;
}

static void
sn28_auth_wait(__unused void *context, unsigned ms)
{
    extern void IOSleep(unsigned int);
    IOSleep(ms);
}

static bool
sn28_verify_pack(struct ace6_hub_i2c *geni)
{
    /* The OnePlus provider uses only the two bootloader slots from the
     * global SMEM item. Keep the hardware's responses and inputs private. */
    const vm_offset_t smem_pa = 0x81d00000;
    vm_offset_t mapping = ml_io_map_unmappable(smem_pa, Sm8750SmemBytes, VM_WIMG_IO);
    if (!mapping) return false;
    uint32_t words[22];
    struct ace6_sn28_auth_slot slots[2];
    _Static_assert(sizeof(words) == sizeof(slots), "SN28 boot SMEM layout");
    const Sm8750SocInfoIo smem = { &mapping, sn28_auth_smem_read };
    Sm8750SocInfoStatus status = Sm8750SmemReadItemPrefix(&smem, ACE6_SN28_AUTH_ITEM, words, sizeof(words));
    ml_io_unmap(mapping, Sm8750SmemBytes);
    bool verified = false;
    if (status == Sm8750SocInfoOk) {
        memcpy(slots, words, sizeof(slots));
        const struct ace6_sn28_auth_io io = { geni, sn28_auth_write, sn28_auth_read, sn28_auth_wait };
        verified = ace6_sn28_verify_slot(&io, &slots[1]) || ace6_sn28_verify_slot(&io, &slots[0]);
    }
    ace6_sn28_clear_auth(slots, sizeof(slots));
    ace6_sn28_clear_auth(words, sizeof(words));
    return verified;
}
