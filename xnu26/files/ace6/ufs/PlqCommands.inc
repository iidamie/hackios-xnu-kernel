
static int plq_prepare_slot(struct plq_state *s, unsigned slot, uint32_t ucd_off,
    uint8_t *data_va, const uint64_t *data_pa, uint8_t op, uint8_t lun, uint32_t lba,
    uint32_t nblks, uint32_t *prds)
{
    bool is_write = op == 0x2a;
    uint32_t is_cap = op == 0x25, data_slot = op == 0x28 || is_cap || is_write;
    uint32_t is_ssu = op == 0x1b;
	uint8_t *ucd = s->dma_va + ucd_off;
	uint32_t xfer = is_cap ? 8u : data_slot ? (nblks * PLQ_UFS_BLOCK) : 0u;
	uint32_t prdt_cnt = 0u;
	memset(ucd, 0, 1024u + s->data_pages * 16u);
	*(uint32_t *)(void *)ucd = 0x01u | (data_slot << 14) | ((is_ssu ? 0xd0u : 0u) << 16) | (slot << 24);
	ucd[12] = (uint8_t)(xfer >> 24);
	ucd[13] = (uint8_t)(xfer >> 16);
	ucd[14] = (uint8_t)(xfer >> 8);
	ucd[15] = (uint8_t)xfer;
	ucd[16] = op;
	if (is_ssu != 0u) {
		ucd[20] = 0x10u;
	} else if (data_slot != 0u) {
		ucd[18] = (uint8_t)(lba >> 24);
		ucd[19] = (uint8_t)(lba >> 16);
		ucd[20] = (uint8_t)(lba >> 8);
		ucd[21] = (uint8_t)lba;
		ucd[23] = (uint8_t)(nblks >> 8);
		ucd[24] = (uint8_t)nblks;

		if (is_cap) plq110_ufs_make_capacity10(slot, ucd);
        if (lun) ucd[2] = lun;
        if (is_write) {
            ucd[1] = 0x20;
            ucd[16] = 0x2a;                     /* WRITE(10) */
	ucd[17] = 0x08;
	ucd[18] = (uint8_t)(lba >> 24);
	ucd[19] = (uint8_t)(lba >> 16);
	ucd[20] = (uint8_t)(lba >> 8);
	ucd[21] = (uint8_t)lba;
	ucd[23] = (uint8_t)(nblks >> 8);
	ucd[24] = (uint8_t)nblks;
	}
        uint32_t left = xfer;
		volatile uint32_t *prd = (volatile uint32_t *)(void *)(ucd + 1024u);
		for (uint32_t p = 0u; left > 0u && p < s->data_pages; p++) {
			uint32_t chunk = left > PLQ_UFS_PAGE_BYTES ? PLQ_UFS_PAGE_BYTES : left;
			uint64_t pa = data_pa[p];
            if (ufs_dma_batch && p && data_pa[p - 1] + PLQ_UFS_PAGE_BYTES == pa) {
                prd[(prdt_cnt - 1) * 4u + 3u] += chunk;
                left -= chunk;
                continue;
            }
			prd[prdt_cnt * 4u + 0u] = (uint32_t)pa;
			prd[prdt_cnt * 4u + 1u] = (uint32_t)(pa >> 32);
			prd[prdt_cnt * 4u + 2u] = 0u;
			prd[prdt_cnt * 4u + 3u] = chunk - 1u;
			left -= chunk;
			prdt_cnt++;
		}
		FlushPoC_DcacheRegion((vm_offset_t)data_va, xfer);
	}

	uint64_t ucd_pa = s->dma_pa + (uint64_t)ucd_off;
	volatile uint32_t *utrd = (volatile uint32_t *)(void *)(s->dma_va + (slot << 5));
	utrd[0] = (1u << 24) | (is_write ? (1u << 25) : (data_slot << 26));
	utrd[2] = 0x0fu;
	utrd[4] = (uint32_t)ucd_pa;
	utrd[5] = (uint32_t)(ucd_pa >> 32);
	utrd[6] = ((512u / 4u) << 16) | (512u / 4u);
	utrd[7] = ((1024u / 4u) << 16) | prdt_cnt;

	if (ufs_dma_batch) {
        FlushPoC_DcacheRegion((vm_offset_t)utrd, 32u);
        FlushPoC_DcacheRegion((vm_offset_t)ucd, 1024u + prdt_cnt * 16u);
    } else {
        FlushPoC_DcacheRegion((vm_offset_t)s->dma_va, PLQ_UFS_PAGE_BYTES);
    }
	if (is_write &&
        (ucd[1] != 0x20 || ucd[2] || ucd[3] != slot || ucd[16] != 0x2a || ucd[17] != 8 ||
         plq110_ufs_be32(ucd + 12) != xfer || plq110_ufs_be32(ucd + 18) != lba ||
         ucd[23] || ucd[24] != nblks || !write_range(lba, nblks))) return EPERM;

    *prds = prdt_cnt;
    return 0;
}

static int plq_slot_result(struct plq_state *s, unsigned slot, uint32_t ucd_off,
    uint8_t *data_va, uint8_t op, uint8_t lun, uint32_t nblks, uint32_t prdt_cnt)
{
    uint8_t *ucd = s->dma_va + ucd_off;
    volatile uint32_t *utrd = (volatile uint32_t *)(void *)(s->dma_va + (slot << 5));
    bool is_write = op == 0x2a;
    uint32_t xfer = op == 0x25 ? 8u : nblks * PLQ_UFS_BLOCK;
    FlushPoC_DcacheRegion((vm_offset_t)utrd, 32u);
    FlushPoC_DcacheRegion((vm_offset_t)ucd, 1024u + prdt_cnt * 16u);
    if (xfer && (!ufs_dma_batch || !is_write)) {
        FlushPoC_DcacheRegion((vm_offset_t)data_va, xfer);
    }
	uint32_t st_val = ((utrd[2] & 0xffu) << 16) | ((uint32_t)ucd[518] << 8) | (uint32_t)ucd[519];
	if (slot <= 1) s->last_st = st_val;
	if (st_val || ucd[512] != 0x21 || ucd[515] != slot || (lun && ucd[514] != lun) ||
        (ucd[513] & 0x60) || ucd[524] || ucd[525] || ucd[526] || ucd[527]) return EIO;
    if (nblks > PLQ_UFS_MAX_BLKS) {
        bool *reported = is_write ? &wide_write_reported : &wide_read_reported;
        if (!*reported) {
            *reported = true;
            hakios_tl("ace6-ufs: wide %s bytes=%u prds=%u\n", is_write ? "write" : "read", xfer, prdt_cnt);
        }
    }
    return 0;
}

__attribute__((noinline)) static int
plq_ufs_issue(uint8_t op, uint8_t lun, uint64_t capacity, uint32_t lba, uint32_t nblks)
{
	struct plq_state *s = plq;
	if (s == NULL || !s->ready) {
		return ENXIO;
	}
	bool is_write = op == 0x2a, is_flush = op == 0x35;
    if (lun && (lun != 5 || (op != 0x25 && op != 0x28))) return EPERM;
    if (is_write && !write_range(lba, nblks)) return EPERM;
    if (is_flush && (!data_enabled || data_failed)) return EPERM;
    uint32_t is_cap = (op == 0x25u), data_slot = (op == 0x28u || is_cap || is_write), is_ssu = (op == 0x1bu);
	if (!data_slot && !is_ssu && !is_flush && op != 0u) {
		return EPERM;
	}
	if ((!data_slot || is_cap) ? (nblks || lba) :
            (!nblks || nblks > transfer_blocks(s) || (uint64_t)lba + nblks > capacity)) {
		return EINVAL;
	}

	if (!owns_idle_list()) return EBUSY;
    uint32_t ucd_off = 0x0400u + (data_slot << 11);
    uint32_t prds;
    int error = plq_prepare_slot(s, data_slot, ucd_off, s->data_va, s->data_pa, op, lun, lba, nblks, &prds);
    if (error != 0 || !owns_idle_list()) return error ? error : EBUSY;
    uint32_t bit = 1u << data_slot;
    plq_hc_wr(PLQ_HC_IS, HC_TRANSFER_COMPLETE);
    plq_hc_wr(PLQ_HC_UTRLCNR, bit);
    plq_hc_wr(PLQ_HC_UTRLDBR, bit);
    bool ok = wait_for_transfer(bit);
    if (!ok || !owns_idle_list()) {
        s->ready = false;
        return ok ? EIO : ETIMEDOUT;
    }
    plq_hc_wr(PLQ_HC_UTRLCNR, bit);
    return plq_slot_result(s, data_slot, ucd_off, s->data_va, op, lun, nblks, prds);
}

static int plq_ufs_exec(uint8_t op, uint32_t lba, uint32_t count)
{
    if (!ufs_profile) return plq_ufs_issue(op, 0, lun_blocks, lba, count);
    uint64_t start = mach_absolute_time();
    int error = plq_ufs_issue(op, 0, lun_blocks, lba, count);
    if (!error) {
        switch (op) {
        case 0x28:
            timing.read_bytes += count * PLQ_UFS_BLOCK;
            ++timing.reads;
            break;
        case 0x2a:
            timing.write_bytes += count * PLQ_UFS_BLOCK;
            ++timing.writes;
            break;
        case 0x35:
            ++timing.flushes;
            break;
        default:
            return error;
        }
        timing.command_ticks += mach_absolute_time() - start;
    }
    return error;
}

static int plq_ufs_exec_ro(uint8_t op, uint32_t lba, uint32_t count)
{
    if (op == 0x2a || op == 0x35) return EPERM;
    return plq_ufs_exec(op, lba, count);
}
