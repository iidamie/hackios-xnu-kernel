__attribute__((noinline)) static int
plq_part_ok(dev_t dev)
{
	struct plq_state *s = plq;
	uint32_t m = (uint32_t)minor(dev);
	return (s != NULL && s->ready && (m == 0u || (m == 1u && data_enabled)) && s->pblks[m] != 0ULL) ? (int)m : -1;
}

static int
plq_ufs_open(dev_t dev, int flags, int fmt __unused, proc_t p __unused)
{
	if (plq_part_ok(dev) < 0) {
		return ENXIO;
	}
	if ((flags & FWRITE) != 0 && minor(dev) != 1) {
		return EROFS;
	}
	if ((flags & FREAD) == 0) {
		return EACCES;
	}
	plq->io_o++;
	return 0;
}

static int
plq_ufs_close(dev_t dev __unused, int flags __unused, int fmt __unused, proc_t p __unused)
{
	plq->io_c++;
	ace6_report_io();
	return 0;
}

static int
plq_ufs_psize(dev_t dev)
{
	int m = plq_part_ok(dev);
	return m < 0 ? -1 : (int)plq->bsize[m];
}

static int
plq_ufs_ioctl(dev_t dev, u_long cmd, caddr_t arg, int flags __unused, proc_t p __unused)
{
	int m = plq_part_ok(dev);
	if (m < 0) {
		return ENXIO;
	}
	struct plq_state *s = plq;
	uint32_t *u32 = (uint32_t *)(void *)arg;
	uint64_t *u64 = (uint64_t *)(void *)arg;
	switch (cmd) {
	case DKIOCGETBLOCKSIZE:
		*u32 = s->bsize[m];
		return 0;
	case DKIOCSETBLOCKSIZE:
		if (*u32 < 512u || *u32 > PLQ_UFS_BLOCK || (*u32 & (*u32 - 1u)) != 0u) {
			return EINVAL;
		}
		s->bsize[m] = *u32;
		return 0;
	case DKIOCGETPHYSICALBLOCKSIZE:
		*u32 = PLQ_UFS_BLOCK;
		return 0;
	case DKIOCGETBLOCKCOUNT:
		*u64 = (s->pblks[m] << 12) / s->bsize[m];
		return 0;
	case DKIOCISWRITABLE:
		*u32 = m == 1;
		return 0;
	case DKIOCSYNCHRONIZE:
    case DKIOCSYNCHRONIZECACHE:
        return m == 1 ? sync_data() : EROFS;
    case DKIOCGETMAXBLOCKCOUNTWRITE:
        if (m != 1) return EROFS;
        *u64 = (transfer_blocks(s) * PLQ_UFS_BLOCK) / s->bsize[m];
        return 0;
    case DKIOCGETMAXBLOCKCOUNTREAD:
		*u64 = (transfer_blocks(s) * PLQ_UFS_BLOCK) / s->bsize[m];
		return 0;
	case DKIOCGETMAXSEGMENTBYTECOUNTREAD:
		*u64 = transfer_blocks(s) * PLQ_UFS_BLOCK;
		return 0;
	default:
		return ENOTTY;
	}
}

static void
plq_ufs_strategy(buf_t bp)
{
	struct plq_state *s = plq;
	int m = plq_part_ok(buf_device(bp));
	uint32_t n = (uint32_t)buf_count(bp);
	int err = 0;

	if (m < 0) {
		err = ENXIO;
		goto done;
	}
	bool write = (buf_flags(bp) & B_READ) == 0;
    if (write && m != 1) {
		err = EROFS;
		goto done;
	}
	uint32_t bs = s->bsize[m];
    if ((uint64_t)buf_blkno(bp) > (s->pblks[m] << 12) / bs) {
        err = EINVAL;
        goto done;
    }
    uint64_t off = (uint64_t)buf_blkno(bp) * bs;
	uint64_t limit = s->pblks[m] << 12;
	if (write && (off >= limit || n > limit - off ||
        (off | n) % PLQ_UFS_BLOCK || !n)) {
        err = EINVAL;
        goto done;
    }
    if (off >= limit) {
		err = (off == limit) ? 0 : EINVAL;
		buf_setresid(bp, n);
		if (err != 0) {
			buf_seterror(bp, err);
		}
		buf_biodone(bp);
		return;
	}
	if ((uint64_t)n > limit - off) {
		n = (uint32_t)(limit - off);
	}
	if (n == 0u) {
		goto done;
	}

    if (ufs_async_depth && n == (uint32_t)buf_count(bp) &&
        !((off | n) % PLQ_UFS_BLOCK) && n / PLQ_UFS_BLOCK <= transfer_blocks(s)) {
        err = async_submit(bp, m, (uint32_t)(s->pstart[m] + off / PLQ_UFS_BLOCK),
            n / PLQ_UFS_BLOCK, write);
        if (!err) return;
        if (err != EOPNOTSUPP) goto done;
        err = 0;
    }
	caddr_t data = (caddr_t)buf_dataptr(bp);
	bool mapped = false;
	if (data == NULL) {
		if (buf_map_range_with_prot(bp, &data, write ? VM_PROT_READ : VM_PROT_DEFAULT) != 0 || data == NULL) {
			err = ENOMEM;
			goto done;
		}
		mapped = true;
	}

	uint8_t *dst = (uint8_t *)data;
	uint32_t rem = n;
    bool locked = lock_io(s, 64);
    if (!locked || os_atomic_load(&closing, acquire)) err = ENXIO;

    while (!err && rem > 0u) {
		uint32_t lba = (uint32_t)(s->pstart[m] + (off >> 12));
		uint32_t skew = (uint32_t)(off & (PLQ_UFS_BLOCK - 1u));
		uint32_t blks = (uint32_t)(((uint64_t)skew + rem + PLQ_UFS_BLOCK - 1u) >> 12);
		if (blks > transfer_blocks(s)) {
			blks = transfer_blocks(s);
		}
		if ((uint64_t)lba - s->pstart[m] + blks > s->pblks[m]) {
			blks = (uint32_t)(s->pblks[m] - ((uint64_t)lba - s->pstart[m]));
		}
		if (write) {
            memcpy(s->data_va, dst, blks * PLQ_UFS_BLOCK);
            err = data_command(0x2a, lba, blks);
        } else {
            err = plq_ufs_exec_ro(0x28u, lba, blks);
        }
		if (err != 0) {
			break;
		}
		uint32_t avail = blks * PLQ_UFS_BLOCK - skew;
		uint32_t take = avail < rem ? avail : rem;
		if (!write) memcpy(dst, s->data_va + skew, take);
		dst += take;
		off += take;
		rem -= take;
		if (!write) s->io_b += blks;
	}
	if (!write) s->io_r++;
	if (err == 0) {
		if (!write) s->io_bytes += n;
	} else {
		s->io_e++;
	}
	if ((err != 0 && s->io_e <= 4u) || (!write && (s->io_r & 1023u) == 1u)) {
		ace6_report_io();
	}
	if (locked) unlock_io(s);
	if (mapped) {
		if (buf_unmap_range(bp) != 0 && !err) err = EIO;
	}

done:
	buf_setresid(bp, (uint32_t)buf_count(bp) - (err == 0 ? n : 0u));
	if (err != 0) {
		buf_seterror(bp, err);
	}
	buf_biodone(bp);
}

static const struct bdevsw plq_ufs_bdevsw = {
	.d_open = plq_ufs_open,
	.d_close = plq_ufs_close,
	.d_strategy = plq_ufs_strategy,
	.d_ioctl = plq_ufs_ioctl,
	.d_dump = eno_dump,
	.d_psize = plq_ufs_psize,
	.d_type = D_DISK,
};

