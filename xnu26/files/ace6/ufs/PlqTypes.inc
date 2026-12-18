#define PLQ_UFS_HC_PHYS       0x1d84000ULL
#define PLQ_UFS_HC_SIZE       0x3000u
#define PLQ_HC_IS             0x20u
#define PLQ_HC_HCS            0x30u
#define PLQ_HC_HCE            0x34u
#define PLQ_HC_UTRLBA         0x50u
#define PLQ_HC_UTRLBAU        0x54u
#define PLQ_HC_UTRLDBR        0x58u
#define PLQ_HC_UTRLRSR        0x60u
#define PLQ_HC_UTRLCNR        0x64u

#define PLQ_UFS_BLOCK         4096u
#define PLQ_UFS_PAGE_BYTES    16384u
#define PLQ_UFS_DATA_PAGES    8u
#define PLQ_UFS_MAX_BLKS      32u
#define PLQ_UFS_ALLOC_BYTES   196608u

struct plq_state {
	vm_offset_t hc, roops;
	uint8_t *dma_va, *data_va, *frame;
	uint64_t dma_pa, data_pa[PLQ_UFS_WIDE_PAGES], pstart[2], pblks[2], os_blks;
	_Atomic uint64_t io_bytes;
	uint32_t data_pages;
	_Atomic uint32_t bsize[2];
	uint32_t uic_a3, last_st, busy, rflush_busy;
	_Atomic uint32_t io_o, io_c, io_r, io_b, io_e;
	uint32_t log_start;
	_Atomic bool ready;
};
_Static_assert(sizeof(struct plq_state) <= PLQ_UFS_PAGE_BYTES, "plq_state");

static struct plq_state *plq;
static inline void
plq110_ufs_make_capacity10(uint8_t tag, uint8_t out[32])
{
	for (unsigned i = 0; i < 32; i++) out[i] = 0;
	out[0] = 0x01;
	out[1] = 0x40; /* device to host */
	out[3] = tag;
	out[15] = 8;
	out[16] = 0x25;
}

static inline uint32_t
plq110_ufs_be32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* Reject the READ CAPACITY(10) sentinel: it needs the 16-byte command. */
static inline bool
plq110_ufs_parse_capacity10(const uint8_t data[8], uint64_t *blocks_out)
{
	if (!data || !blocks_out) return false;
	uint32_t last = plq110_ufs_be32(data);
	if (last == UINT32_MAX || last < 4 || plq110_ufs_be32(data + 4) != PLQ110_UFS_BLOCK_BYTES) return false;
	*blocks_out = (uint64_t)last + 1;
	return true;
}

static inline uint32_t
plq_gpt_u32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline uint64_t
plq_gpt_u64(const uint8_t *p)
{
	return (uint64_t)plq_gpt_u32(p) | (uint64_t)plq_gpt_u32(p + 4) << 32;
}

static inline bool
plq_gpt_equal(const uint8_t *a, const uint8_t *b, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++) {
		if (a[i] != b[i]) return false;
	}
	return true;
}

static inline bool
plq_gpt_zero(const uint8_t *p, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++) {
		if (p[i] != 0) return false;
	}
	return true;
}

static inline uint32_t
plq_gpt_crc(const uint8_t *p, uint32_t n, bool header)
{
	uint32_t crc = UINT32_MAX;
	for (uint32_t i = 0; i < n; i++) {
		uint8_t byte = (header && i >= 16 && i < 20) ? 0 : p[i];
		crc ^= byte;
		for (unsigned bit = 0; bit < 8; bit++) {
			crc = (crc >> 1) ^ ((0u - (crc & 1u)) & 0xedb88320u);
		}
	}
	return ~crc;
}

static inline bool
plq_gpt_header_ok(const uint8_t *h)
{
	static const uint8_t sig[8] = { 'E', 'F', 'I', ' ', 'P', 'A', 'R', 'T' };
	uint32_t size = plq_gpt_u32(h + 12);
	return plq_gpt_equal(h, sig, 8) && plq_gpt_u32(h + 8) == 0x10000u &&
	       size >= 92u && size <= PLQ110_UFS_BLOCK_BYTES && plq_gpt_u32(h + 20) == 0u &&
	       plq_gpt_u32(h + 16) == plq_gpt_crc(h, size, true) &&
	       (plq_gpt_u32(h + 80) == 32u || plq_gpt_u32(h + 80) == 128u) && plq_gpt_u32(h + 84) == 128u &&
	       !plq_gpt_zero(h + 56, 16);
}

/* Match the whole UTF-16LE field; no prefixes or hidden suffixes. */
static inline bool
plq_gpt_name(const uint8_t *entry, const char *name)
{
	unsigned i = 0;
	while (i < 36 && name[i] != 0) {
		if (entry[56 + 2 * i] != (uint8_t)name[i] || entry[57 + 2 * i] != 0) return false;
		i++;
	}
	return i < 36 && plq_gpt_zero(entry + 56 + 2 * i, 72 - 2 * i);
}

