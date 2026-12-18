/* K90 6a5f794: prove a read wakes the Qualcomm link before leaving AHIT
 * enabled. PLQ110 retains its own UTR list, DMA and write-range checks. */
#define HC_AHIT 0x18u
#define HC_AUTO_H8 (1u << 23)
#define HC_HW_VERSION 0xe4u
#define HC_HW_H8_ENTER 0x2700u
#define HC_HW_H8_EXIT 0x270cu
#define HC_H8_TRANSITIONS (HC_HIBERN8_EXIT | (1u << 6))
#define HC_UIC_COMPLETE (1u << 10)
#define TX_FSM_LANE0 (0x41u << 16)
#define TX_FSM_HIBERN8 1u
#define TX_FSM_ACTIVE 5u
#define AHIT_MS(ms) ((3u << 10) | (ms))

static bool ufs_ahit_owned;
static uint32_t ufs_h8_enter, ufs_h8_exit;

static bool ufs_h8_finish(void)
{
    if (!ufs_ahit_owned) return true;
    if (!owns_idle_list()) return false;
    plq_hc_wr(HC_AHIT, 0);
    if (plq_hc_rd(HC_AHIT) || !plq_uic_cmd(1, TX_FSM_LANE0)) return false;
    if (plq->uic_a3 == TX_FSM_HIBERN8) {
        plq_hc_wr(PLQ_HC_IS, HC_HIBERN8_EXIT);
        if (!plq_uic_cmd(0x18, 0) ||
            !plq_ufs_wait_mask(PLQ_HC_IS, HC_HIBERN8_EXIT, HC_HIBERN8_EXIT, 50000) ||
            ((plq_hc_rd(PLQ_HC_HCS) >> 8) & 7u) != 1u) return false;
        plq_hc_wr(PLQ_HC_IS, HC_HIBERN8_EXIT);
        if (!plq_uic_cmd(1, TX_FSM_LANE0)) return false;
    }
    if (plq->uic_a3 != TX_FSM_ACTIVE || !owns_idle_list()) return false;
    plq_hc_wr(PLQ_HC_IS, HC_UIC_COMPLETE);
    if (plq_hc_rd(PLQ_HC_IS) & (HC_UIC_COMPLETE | HC_H8_TRANSITIONS)) return false;
    ufs_ahit_owned = false;
    return true;
}

static bool ufs_h8_start(uint32_t cap, const uint8_t *gpt)
{
    uint32_t enabled = 0;
    if (!PE_parse_boot_argn("ace6_ufs_ahit", &enabled, sizeof(enabled)) || enabled != 1) return true;
    uint32_t version = plq_hc_rd(HC_HW_VERSION);
    if (!(cap & HC_AUTO_H8) || (version >> 28) != 6 || plq_hc_rd(HC_AHIT) ||
        !owns_idle_list() || (plq_hc_rd(PLQ_HC_IS) & HC_H8_TRANSITIONS)) {
        hakios_tl("ace6-ufs: Auto-Hibern8 unavailable hw=%08x ahit=%x\n", version, plq_hc_rd(HC_AHIT));
        return true;
    }
    if (!plq_uic_cmd(1, TX_FSM_LANE0) || plq->uic_a3 != TX_FSM_ACTIVE) {
        hakios_tl("ace6-ufs: Auto-Hibern8 skipped, TX lane state=%u\n", plq->uic_a3);
        return idle();
    }
    plq_hc_wr(PLQ_HC_IS, HC_UIC_COMPLETE);
    uint32_t entered = plq_hc_rd(HC_HW_H8_ENTER), exited = plq_hc_rd(HC_HW_H8_EXIT);
    ufs_ahit_owned = true;
    plq_hc_wr(HC_AHIT, AHIT_MS(5));
    bool configured = plq_hc_rd(HC_AHIT) == AHIT_MS(5);
    for (unsigned i = 0; configured && i < 25 && plq_hc_rd(HC_HW_H8_ENTER) == entered &&
        !(plq_hc_rd(PLQ_HC_IS) & (HC_FATAL | HC_H8_TRANSITIONS)); ++i) IOSleep(1);
    bool asleep = configured && plq_hc_rd(HC_HW_H8_ENTER) - entered == 1 &&
        plq_hc_rd(HC_HW_H8_EXIT) == exited && !(plq_hc_rd(PLQ_HC_IS) & (HC_FATAL | HC_H8_TRANSITIONS));
    int error = asleep ? plq_ufs_exec_ro(0x28, 1, 1) : 0;
    uint32_t entries = plq_hc_rd(HC_HW_H8_ENTER) - entered;
    uint32_t exits = plq_hc_rd(HC_HW_H8_EXIT) - exited;
    bool proof = asleep && !error && entries >= 1 && entries <= 2 && exits == 1 &&
        plq_gpt_equal(gpt, plq->data_va, PLQ_UFS_BLOCK);
    if (!ufs_h8_finish()) return false;
    if (proof) {
        ufs_h8_enter = plq_hc_rd(HC_HW_H8_ENTER);
        ufs_h8_exit = plq_hc_rd(HC_HW_H8_EXIT);
        ufs_ahit_owned = true;
        plq_hc_wr(HC_AHIT, AHIT_MS(50));
        if (plq_hc_rd(HC_AHIT) != AHIT_MS(50) && !ufs_h8_finish()) return false;
    }
    hakios_tl("ace6-ufs: Auto-Hibern8 read_wake=%u error=%d enter=%u exit=%u runtime_ahit=%x\n",
        (unsigned)proof, error, entries, exits, plq_hc_rd(HC_AHIT));
    return plq->ready;
}
