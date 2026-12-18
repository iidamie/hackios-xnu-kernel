/* K90 darwin_nvram layout. Use the two CHRP banks at the partition start. */
static uint8_t nvram_banks[ACE6_NVRAM_BANK_COUNT][ACE6_NVRAM_BANK_SIZE];
static bool nvram_valid[ACE6_NVRAM_BANK_COUNT];
static uint32_t nvram_bank;

static bool nvram_header(const uint8_t *image, uint8_t signature, uint16_t bytes, const char *name)
{
    uint32_t sum = image[0];
    for (unsigned i = 2; i < 16; ++i) sum += image[i];
    while (sum > 255) sum = (sum & 255) + (sum >> 8);
    return image[0] == signature && image[1] == sum && image[2] + 256u * image[3] == bytes / 16u &&
        !memcmp(image + 4, name, 12);
}

static bool nvram_whole(const uint8_t *image)
{
    static const char bank_name[12] = "nvram", common_name[12] = "common";
    if (!nvram_header(image, 0x5a, 32, bank_name) ||
        !nvram_header(image + 32, 0x70, ACE6_NVRAM_BANK_SIZE - 32, common_name)) return false;
    uint32_t lo = 1, hi = 0;
    for (unsigned i = 20; i < ACE6_NVRAM_BANK_SIZE; ++i) {
        lo = (lo + image[i]) % 65521u;
        hi = (hi + lo) % 65521u;
    }
    return plq_gpt_u32(image + 16) == ((hi << 16) | lo);
}

static void nvram_load(uint32_t start)
{
    for (unsigned bank = 0; bank < ACE6_NVRAM_BANK_COUNT; ++bank) {
        uint8_t *image = nvram_banks[bank];
        if (!read_blocks(start + 2 * bank, 2, image)) {
            hakios_tl("ace6-nvram: bank %u read failed\n", bank);
            return;
        }
        nvram_valid[bank] = nvram_whole(image);
    }
    uint32_t delta = plq_gpt_u32(nvram_banks[1] + 20) - plq_gpt_u32(nvram_banks[0] + 20);
    nvram_bank = nvram_valid[1] && (!nvram_valid[0] || delta < (1u << 31));
    nvram_start = start;
    nvram_loaded = true;
    hakios_tl("ace6-nvram: loaded valid=%u/%u bank=%u generation=%u\n",
        nvram_valid[0], nvram_valid[1], nvram_bank,
        nvram_valid[nvram_bank] ? plq_gpt_u32(nvram_banks[nvram_bank] + 20) : 0);
}

/* Called from the CHRP handler with its controller lock held. */
uint32_t ace6_nvram_position(uint32_t *generation)
{
    *generation = nvram_valid[nvram_bank] ? plq_gpt_u32(nvram_banks[nvram_bank] + 20) : 0;
    return nvram_bank;
}

int ace6_nvram_read(uint32_t bank, uint32_t offset, void *buffer, uint32_t size)
{
    if (!nvram_loaded || bank >= ACE6_NVRAM_BANK_COUNT || offset > ACE6_NVRAM_BANK_SIZE ||
        size > ACE6_NVRAM_BANK_SIZE - offset) return EINVAL;
    if (nvram_valid[bank]) memcpy(buffer, nvram_banks[bank] + offset, size);
    else memset(buffer, 0, size);
    return 0;
}

int ace6_nvram_commit(uint32_t bank, const uint8_t *image)
{
    if (!nvram_loaded) return ENXIO;
    if (bank >= ACE6_NVRAM_BANK_COUNT || bank == nvram_bank || !nvram_whole(image)) return EINVAL;
    uint32_t generation, current = ace6_nvram_position(&generation);
    uint32_t next = plq_gpt_u32(image + 20), delta = next - generation;
    if (nvram_valid[current] && (!delta || delta >= (1u << 31))) return EINVAL;
    if (!lock_io(plq, 0)) return ENXIO;
    int error = ENXIO;
    if (!os_atomic_load(&closing, acquire) && plq->ready && nvram_loaded && data_enabled && !nvram_failed) {
        uint32_t lba = nvram_start + 2 * bank;
        /* K90 commits the tail before the header bearing the generation.
         * Hold the DMA/command lock across both writes and the cache barriers. */
        memcpy(plq->data_va, image + PLQ_UFS_BLOCK, PLQ_UFS_BLOCK);
        error = plq_ufs_exec(0x2a, lba + 1, 1);
        if (!error) error = plq_ufs_exec(0x35, 0, 0);
        if (!error) {
            memcpy(plq->data_va, image, PLQ_UFS_BLOCK);
            error = plq_ufs_exec(0x2a, lba, 1);
        }
        if (!error) error = plq_ufs_exec(0x35, 0, 0);
        if (!error) {
            memcpy(nvram_banks[bank], image, ACE6_NVRAM_BANK_SIZE);
            nvram_valid[bank] = true;
            nvram_bank = bank;
        } else {
            nvram_failed = true;
        }
    }
    unlock_io(plq);
    hakios_tl("ace6-nvram: commit bank=%u generation=%u error=%d\n", bank, next, error);
    return error;
}
