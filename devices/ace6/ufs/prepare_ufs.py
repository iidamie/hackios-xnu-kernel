"""Stage PLQ110 UFS transport and K90 Data writes for XNU and host tests."""
from pathlib import Path
import shutil


def between(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i + len(start))]


def change(s, old, new):
    if s.count(old) != 1:
        raise ValueError('PLQ110 UFS source changed at ' + old)
    return s.replace(old, new)


def separate_submission(cmd):
    """Share PLQ110 descriptor setup and result validation with per-slot I/O."""
    setup = between(cmd, '\tuint8_t *ucd =', '\tuint32_t bit =')
    setup = setup.replace('s->data_pa[', 'data_pa[').replace('s->data_va', 'data_va')
    setup = setup.replace('data_slot << 5', 'slot << 5').replace('data_slot << 24', 'slot << 24')
    setup = setup.replace('plq110_ufs_make_capacity10(1, ucd)', 'plq110_ufs_make_capacity10(slot, ucd)')
    guard = between(cmd, '\tif (is_write &&\n', '    plq_hc_wr(PLQ_HC_IS')
    guard = guard.replace('ucd[2] ||', 'ucd[2] || ucd[3] != slot ||')
    result = between(cmd, '\tuint32_t st_val', '\n}') + '\n}\n'
    result = result.replace('s->last_st = st_val;', 'if (slot <= 1) s->last_st = st_val;')
    result = result.replace('ucd[515] != data_slot', 'ucd[515] != slot')
    headers = '''
static int plq_prepare_slot(struct plq_state *s, unsigned slot, uint32_t ucd_off,
    uint8_t *data_va, const uint64_t *data_pa, uint8_t op, uint32_t lba,
    uint32_t nblks, uint32_t *prds)
{
    bool is_write = op == 0x2a;
    uint32_t is_cap = op == 0x25, data_slot = op == 0x28 || is_cap || is_write;
    uint32_t is_ssu = op == 0x1b;
''' + setup + guard + '''
    *prds = prdt_cnt;
    return 0;
}

static int plq_slot_result(struct plq_state *s, unsigned slot, uint32_t ucd_off,
    uint8_t *data_va, uint8_t op, uint32_t nblks, uint32_t prdt_cnt)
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
''' + result
    issue = cmd[:cmd.index('\tuint8_t *ucd =')] + '''    uint32_t prds;
    int error = plq_prepare_slot(s, data_slot, ucd_off, s->data_va, s->data_pa, op, lba, nblks, &prds);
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
    return plq_slot_result(s, data_slot, ucd_off, s->data_va, op, nblks, prds);
}
'''
    return headers + '\n' + issue


def stage(plq, target):
    target.mkdir(exist_ok=True, parents=True)
    source = (plq/'plq110-ufs-launchd.inc').read_text()
    probe = (plq/'plq110-ufs-probe.inc').read_text()
    cap = (plq/'plq110-ufs-capacity.h').read_text()
    gpt = (plq/'plq110-ufs-gpt.h').read_text()
    regs = between(source, '#define PLQ_UFS_HC_PHYS', '#define PLQ_RAMOOPS')
    regs += between(source, '#define PLQ_HC_IS ', '#define PLQ_LOG5_FRAME_BYTES')
    regs += between(source, 'struct plq_state {', 'static vm_offset_t plq_roops_va;')
    regs = change(regs, 'data_pa[PLQ_UFS_DATA_PAGES]', 'data_pa[PLQ_UFS_WIDE_PAGES]')
    regs = change(regs, 'uint32_t bsize[2];', 'uint32_t data_pages;\n\tuint32_t bsize[2];')
    regs = change(regs, 'sizeof(struct plq_state) <= 256u', 'sizeof(struct plq_state) <= PLQ_UFS_PAGE_BYTES')
    regs = change(regs, 'bool ready;', '_Atomic bool ready;')
    regs = change(regs, 'uint32_t bsize[2];', '_Atomic uint32_t bsize[2];')
    regs = change(regs, 'uint32_t io_o, io_c, io_r, io_b, io_e;',
                  '_Atomic uint32_t io_o, io_c, io_r, io_b, io_e;')
    regs = change(regs, 'os_blks, io_bytes;', 'os_blks;\n\t_Atomic uint64_t io_bytes;')
    regs += between(cap, 'static inline void\nplq110_ufs_make_capacity10', '#endif')
    # Keep the community CRC, UTF-16 name matching and both GPT header checks.
    # Accept stock Android without darwin_var / darwin_nvram. No write helpers.
    regs += between(gpt, 'static inline uint32_t\nplq_gpt_u32', 'static inline bool\nplq110_gpt_validate')
    regs = change(regs, 'plq_gpt_u32(h + 80) == 32u',
                  '(plq_gpt_u32(h + 80) == 32u || plq_gpt_u32(h + 80) == 128u)')
    (target/'PlqTypes.inc').write_text(regs)
    # The board's GCC/HWCG check must run before any UFS controller access.
    gate = between(probe, 'static inline uint32_t\nplq_rd32', 'void plq110_ufs_probe(void);')
    gate += 'static vm_offset_t plq_probe(void)\n{\n' + between(probe, '\tvm_offset_t gcc =', '\tuint32_t cap ')
    gate = gate.replace('return;', 'return 0;').replace('printf(', 'hakios_tl(') + '\treturn hc;\n}\n'
    regs_io = between(source, '__attribute__((noinline)) static uint32_t\nplq_hc_rd', 'void plq110_ramoops_flush_console(void);')
    wait = between(source, '__attribute__((noinline)) static bool\nplq_ufs_wait_mask',
                   '__attribute__((noinline)) static int\nplq_ufs_exec_ro')
    wait = change(wait, 'plq_hc_wr(0x94u, arg1);',
                  'plq_hc_wr(0x94u, arg1);\n\tplq_hc_wr(0x98u, 0);\n\tplq_hc_wr(0x9cu, 0);')
    (target/'PlqHardware.inc').write_text(gate + regs_io + wait)
    cmd = between(source, '__attribute__((noinline)) static int\nplq_ufs_exec_ro',
                  '__attribute__((noinline)) static bool\nplq_gpt_name_eq')
    # Use the pinned K90 WRITE(10) CDB on PLQ110's serialized data slot.
    k90 = plq.parents[3] / 'k90-kernel/xnu/files/bsd/dev/annibale/annibale_ufshc_rw.inc'
    write = between(k90.read_text(), 'hc_make_write(struct hc_cmd', 'static void\nhc_make_tur')
    write = between(write, 'c->upiu[16] = 0x2a;', 'c->dw0 =').replace('c->upiu', 'ucd')
    write = write.replace('blocks', 'nblks').replace('fua ? 0x08 : 0x00', '0x08')
    cmd = change(cmd, 'plq_ufs_exec_ro(', 'plq_ufs_issue(')
    cmd = change(cmd, 'uint32_t is_rd = (op == 0x28u)', '''bool is_write = op == 0x2a, is_flush = op == 0x35;
    if (is_write && !write_range(lba, nblks)) return EPERM;
    if (is_flush && (!data_enabled || data_failed)) return EPERM;
    uint32_t is_cap = (op == 0x25u), is_rd = (op == 0x28u || is_cap || is_write)''')
    cmd = change(cmd, '!is_rd && !is_ssu', '!is_rd && !is_ssu && !is_flush')
    cmd = change(cmd, 'if (is_rd != 0u && (nblks == 0u || nblks > PLQ_UFS_MAX_BLKS))',
                 '''if ((!is_rd || is_cap) ? (nblks || lba) :
            (!nblks || nblks > transfer_blocks(s) || (uint64_t)lba + nblks > lun_blocks))''')
    cmd = change(cmd, 'uint32_t ucd_off =', '''if (!owns_idle_list()) return EBUSY;
    uint32_t ucd_off =''')
    cmd = change(cmd, 'uint32_t xfer = is_rd ?', 'uint32_t xfer = is_cap ? 8u : is_rd ?')
    cmd = change(cmd, 'uint32_t left = xfer;', '''if (is_cap) plq110_ufs_make_capacity10(1, ucd);
        if (is_write) {
            ucd[1] = 0x20;
            ''' + write + '''}
        uint32_t left = xfer;''')
    cmd = change(cmd, '(is_rd << 26)', '(is_write ? (1u << 25) : (is_rd << 26))')
    # Match K90's 256 KiB maximum PRD and preserve the PLQ110 UCD layout.
    cmd = change(cmd, '1024u + PLQ_UFS_DATA_PAGES * 16u', '1024u + s->data_pages * 16u')
    cmd = change(cmd, 'p < PLQ_UFS_DATA_PAGES', 'p < s->data_pages')
    cmd = change(cmd, 'uint64_t pa = s->data_pa[p];', '''uint64_t pa = s->data_pa[p];
            if (ufs_dma_batch && p && s->data_pa[p - 1] + PLQ_UFS_PAGE_BYTES == pa) {
                prd[(prdt_cnt - 1) * 4u + 3u] += chunk;
                left -= chunk;
                continue;
            }''')
    for i in range(4):
        cmd = change(cmd, f'prd[p * 4u + {i}u]', f'prd[prdt_cnt * 4u + {i}u]')
    # Limit cache maintenance to PLQ110's active UTRD and UCD ranges.
    # Synchronize the read bounce buffer both before and after DMA.
    descriptor_flush = '''if (ufs_dma_batch) {
        FlushPoC_DcacheRegion((vm_offset_t)utrd, 32u);
        FlushPoC_DcacheRegion((vm_offset_t)ucd, 1024u + prdt_cnt * 16u);
    } else {
        FlushPoC_DcacheRegion((vm_offset_t)s->dma_va, PLQ_UFS_PAGE_BYTES);
    }'''
    flush = 'FlushPoC_DcacheRegion((vm_offset_t)s->dma_va, PLQ_UFS_PAGE_BYTES);'
    cmd = change(cmd, flush + '\n\tuint32_t bit', descriptor_flush + '\n\tuint32_t bit')
    cmd = change(cmd, flush + '\n\tif (is_rd != 0u)', descriptor_flush + '\n\tif (is_rd != 0u && (!ufs_dma_batch || !is_write))')
    cmd = change(cmd, 'plq_hc_wr(PLQ_HC_UTRLCNR, bit);\n\tplq_hc_wr(PLQ_HC_UTRLDBR, bit);', '''if (is_write &&
        (ucd[1] != 0x20 || ucd[2] || ucd[16] != 0x2a || ucd[17] != 8 ||
         plq110_ufs_be32(ucd + 12) != xfer || plq110_ufs_be32(ucd + 18) != lba ||
         ucd[23] || ucd[24] != nblks || !write_range(lba, nblks))) return EPERM;
    plq_hc_wr(PLQ_HC_IS, HC_TRANSFER_COMPLETE);
    plq_hc_wr(PLQ_HC_UTRLCNR, bit);
    plq_hc_wr(PLQ_HC_UTRLDBR, bit);''')
    cmd = change(cmd, 'if ((plq_hc_rd(PLQ_HC_UTRLDBR) & bit) != 0u)', 'if (!owns_idle_list())')
    cmd = change(cmd, 'plq_ufs_wait_mask(PLQ_HC_UTRLDBR, bit, 0u, 2000000ULL)', 'wait_for_transfer(bit)')
    cmd = change(cmd, 'if (!ok) {\n\t\treturn ETIMEDOUT;', '''if (!ok || !owns_idle_list()) {
        s->ready = false;
        return ok ? EIO : ETIMEDOUT;''')
    cmd = change(cmd, 'return st_val == 0u ? 0 : EIO;', r'''if (st_val || ucd[512] != 0x21 || ucd[515] != is_rd ||
        (ucd[513] & 0x60) || ucd[524] || ucd[525] || ucd[526] || ucd[527]) return EIO;
    if (nblks > PLQ_UFS_MAX_BLKS) {
        bool *reported = is_write ? &wide_write_reported : &wide_read_reported;
        if (!*reported) {
            *reported = true;
            hakios_tl("ace6-ufs: wide %s bytes=%u prds=%u\n", is_write ? "write" : "read", xfer, prdt_cnt);
        }
    }
    return 0;''')
    cmd = cmd.replace('is_rd', 'data_slot')
    cmd = separate_submission(cmd)
    cmd += '''
static int plq_ufs_exec(uint8_t op, uint32_t lba, uint32_t count)
{
    if (!ufs_profile) return plq_ufs_issue(op, lba, count);
    uint64_t start = mach_absolute_time();
    int error = plq_ufs_issue(op, lba, count);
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
'''
    (target/'PlqCommands.inc').write_text(cmd)
    # Reuse the BSD read path and align its advertised limits with the DMA buffer.
    bsd = between(source, '__attribute__((noinline)) static int\nplq_part_ok', 'void plq_console_watchdog(')
    bsd = change(bsd, 'm < 2u', '(m == 0u || (m == 1u && data_enabled))')
    bsd = change(bsd, 'if ((flags & FWRITE) != 0)', 'if ((flags & FWRITE) != 0 && minor(dev) != 1)')
    bsd = change(bsd, '*u32 = 0u;', '*u32 = m == 1;')
    bsd = change(bsd, 'case DKIOCGETMAXBLOCKCOUNTREAD:', '''case DKIOCSYNCHRONIZE:
    case DKIOCSYNCHRONIZECACHE:
        return m == 1 ? sync_data() : EROFS;
    case DKIOCGETMAXBLOCKCOUNTWRITE:
        if (m != 1) return EROFS;
        *u64 = (PLQ_UFS_MAX_BLKS * PLQ_UFS_BLOCK) / s->bsize[m];
        return 0;
    case DKIOCGETMAXBLOCKCOUNTREAD:''')
    bsd = bsd.replace('PLQ_UFS_MAX_BLKS', 'transfer_blocks(s)')
    bsd = change(bsd, 'if ((buf_flags(bp) & B_READ) == 0)', '''bool write = (buf_flags(bp) & B_READ) == 0;
    if (write && m != 1)''')
    # Like common UFS, map only this request's range of a shared UPL. For
    # writes we only read the source pages. A writable kernel alias can mark
    # the pages modified again during the very I/O intended to clean them.
    bsd = change(bsd, 'buf_map(bp, &data)',
                 'buf_map_range_with_prot(bp, &data, write ? VM_PROT_READ : VM_PROT_DEFAULT)')
    bsd = change(bsd, 'buf_unmap(bp);', 'if (buf_unmap_range(bp) != 0 && !err) err = EIO;')
    bsd = bsd.replace('plq110_ramoops_flush_console();', 'ace6_report_io();')
    bsd = change(bsd, 'uint64_t off = (uint64_t)buf_blkno(bp) * (uint64_t)s->bsize[m];', '''uint32_t bs = s->bsize[m];
    if ((uint64_t)buf_blkno(bp) > (s->pblks[m] << 12) / bs) {
        err = EINVAL;
        goto done;
    }
    uint64_t off = (uint64_t)buf_blkno(bp) * bs;''')
    bsd = change(bsd, 'if (off >= limit)', '''if (write && (off >= limit || n > limit - off ||
        (off | n) % PLQ_UFS_BLOCK || !n)) {
        err = EINVAL;
        goto done;
    }
    if (off >= limit)''')
    bsd = change(bsd, 'err = plq_ufs_exec_ro(0x28u, lba, blks);', '''if (write) {
            memcpy(s->data_va, dst, blks * PLQ_UFS_BLOCK);
            err = data_command(0x2a, lba, blks);
        } else {
            err = plq_ufs_exec_ro(0x28u, lba, blks);
        }''')
    bsd = change(bsd, 'memcpy(dst, s->data_va + skew, take);', 'if (!write) memcpy(dst, s->data_va + skew, take);')
    bsd = change(bsd, 's->io_b += blks;', 'if (!write) s->io_b += blks;')
    bsd = change(bsd, 's->io_r++;', 'if (!write) s->io_r++;')
    bsd = change(bsd, '(s->io_r & 1023u) == 1u', '(!write && (s->io_r & 1023u) == 1u)')
    bsd = change(bsd, 's->io_bytes += n;', 'if (!write) s->io_bytes += n;')
    bsd = change(bsd, '(skew + rem + PLQ_UFS_BLOCK - 1u) >> 12',
                 '(uint32_t)(((uint64_t)skew + rem + PLQ_UFS_BLOCK - 1u) >> 12)')
    bsd = change(bsd, between(bsd, '\tfor (uint32_t sp = 0u;', '\twhile (rem > 0u)'), '''    bool locked = lock_io(s, 64);
    if (!locked || os_atomic_load(&closing, acquire)) err = ENXIO;
''')
    bsd = change(bsd, '\tcaddr_t data = (caddr_t)buf_dataptr(bp);', '''    if (ufs_async_depth && n == (uint32_t)buf_count(bp) &&
        !((off | n) % PLQ_UFS_BLOCK) && n / PLQ_UFS_BLOCK <= transfer_blocks(s)) {
        err = async_submit(bp, m, (uint32_t)(s->pstart[m] + off / PLQ_UFS_BLOCK),
            n / PLQ_UFS_BLOCK, write);
        if (!err) return;
        if (err != EOPNOTSUPP) goto done;
        err = 0;
    }
\tcaddr_t data = (caddr_t)buf_dataptr(bp);''')
    bsd = change(bsd, '\twhile (rem > 0u)', '''
    while (!err && rem > 0u)''')
    bsd = change(bsd, 'os_atomic_store(&s->busy, 0u, release);', 'if (locked) unlock_io(s);')
    (target/'PlqBlock.inc').write_text(bsd)
    unit = target/'Ace6Ufs.c'
    shutil.copyfile(Path(__file__).with_name(unit.name), unit)
    for name in ('Ace6Nvram.h', 'Ace6Nvram.inc', 'Ace6UfsCompletion.inc', 'Ace6UfsHibern8.inc', 'Ace6UfsAsync.inc'):
        shutil.copyfile(Path(__file__).with_name(name), target/name)
    spi = Path(__file__).parents[3] / 'xnu/files/osfmk/arm64/gic_v3_spi_state.h'
    shutil.copyfile(spi, target / spi.name)
    return unit
