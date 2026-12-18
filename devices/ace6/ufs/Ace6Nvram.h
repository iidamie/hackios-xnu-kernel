#ifndef ACE6_NVRAM_H
#define ACE6_NVRAM_H

#define ACE6_NVRAM_BANK_SIZE 8192u
#define ACE6_NVRAM_BANK_COUNT 2u
#define ACE6_NVRAM_BLOCKS 4u

#ifdef __cplusplus
extern "C" {
#endif
bool ace6_nvram_proxy(const uint8_t **image, uint32_t *bank);
uint32_t ace6_nvram_position(uint32_t *generation);
int ace6_nvram_read(uint32_t bank, uint32_t offset, void *buffer, uint32_t size);
int ace6_nvram_commit(uint32_t bank, const uint8_t *image);
void ace6_nvram_register(void);
void ace6_nvram_sync_on_return(void);
#ifdef __cplusplus
}
#endif

#endif
