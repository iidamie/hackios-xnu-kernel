
/* Stop the station while the kernel workers can still run. On the final return
 * hold the PCIe endpoint in reset before the firmware gets its memory back. */
void ace6_wifi_stop(void);
bool ace6_wifi_quiesce(void);
bool ace6_mhi_stop(void);

void
ace6_wifi_stop(void)
{
    unsigned idle = 0;
    if (__atomic_compare_exchange_n(&ace6_wifi_state, &idle, 3, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return;
    if (__atomic_load_n(&ace6_wifi_state, __ATOMIC_ACQUIRE) != 2) return;
    if (mhi_pcie_radio()) {
        loader_log_line("ace6-wifi: stopping station and ath12k\n");
        ace6_lx_compat_stop();
        loader_log_line("ace6-wifi: station and ath12k stopped\n");
    }
    if (ace6_mhi_stop() && ace6_wifi_quiesce()) {
        __atomic_store_n(&ace6_wifi_state, 3, __ATOMIC_RELEASE);
    }
}

bool
ace6_wifi_quiesce(void)
{
    unsigned state = __atomic_load_n(&ace6_wifi_state, __ATOMIC_ACQUIRE);
    if (state == 0 || state == 3) return true;
    if (state != 2 || tlmm == 0) {
        loader_log_line("ace6-wifi: endpoint reset deferred, initialization incomplete\n");
        return false;
    }

    const vm_offset_t perst = tlmm + 102 * 0x1000;
    const vm_offset_t wlan_en = tlmm + 16 * 0x1000;
    wr(perst + 4, 0);
    wr(perst, 0x201);
    wr(wlan_en + 4, 0);
    wr(wlan_en, 0x2c1);
    bool stopped = rd(perst) == 0x201 && rd(wlan_en) == 0x2c1 &&
        ((rd(perst + 4) | rd(wlan_en + 4)) & 3) == 0;
    loader_log_line(stopped ? "ace6-wifi: PERST asserted and WLAN_EN low\n" :
                    "ace6-wifi: endpoint reset could not be confirmed\n");
    return stopped;
}
