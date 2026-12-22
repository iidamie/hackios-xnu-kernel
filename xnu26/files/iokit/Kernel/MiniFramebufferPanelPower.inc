/* AA605 DCS sleep with VDDIO, VCI and reset retained. All transitions use dcs.lock. */
static TUNABLE(uint32_t, gPanelSleep, "ace6_panel_sleep", 0);

static struct {
	bool held;          /* atomic: block the presenter before touching DPU registers or buffers */
	bool displayOn;     /* verified at the panel, before the first resumed DPU refresh */
	bool handback;      /* prevent new sleep or DBV transactions once orderly return begins */
} panelPower;

static bool
panel_power_holds_scanout(void)
{
	return __atomic_load_n(&panelPower.held, __ATOMIC_ACQUIRE);
}

static void
panel_power_hold_scanout(bool held)
{
	__atomic_store_n(&panelPower.held, held, __ATOMIC_RELEASE);
}

static bool
panel_power_command(uint8_t type, uint8_t command, bool lp, unsigned settleMs)
{
	if (dcs_state() != DCS_READY) {
		return false;
	}
	struct dcs_regs before, after;
	/* Short packet: LAST, data type, second payload byte (zero), first byte. */
	uint32_t word = 0x80000000u | (uint32_t)type << 16 | command;
	dcs_snap(&before);
	const char *failure = dcs_send(&word, 1, 4, true, lp);
	dcs_snap(&after);
	if (failure == NULL) {
		failure = dcs_problem(&before, &after);
	}
	annibale_tl("fb panel: cmd=%02x type=%02x lp=%u result=%s\n", command, type, lp,
	    failure == NULL ? "sent" : failure);
	if (failure != NULL) {
		dcs_fail(failure);
		return false;
	}
	IOSleep(settleMs);
	return true;
}

static bool
panel_power_sleep_locked(void)
{
	/* PLQ110 stock trace: HS short writes, Display Off then Sleep In, with 20/120 ms waits. */
	panelPower.displayOn = false;
	if (!panel_power_command(0x05, 0x28, false, 20) || !panel_power_command(0x05, 0x10, false, 120)) {
		return false;
	}
	/* DCS 0x0a bit 4 is Sleep Out and bit 2 is Display On. */
	int32_t mode = dcs_read(0x0a, 1, true);
	bool confirmed = mode >= 0 && (mode & 0x14) == 0;
	annibale_tl("fb panel: sleep power_mode=%d confirmed=%u\n", mode, confirmed);
	return confirmed;
}

static bool
panel_power_wake_locked(void)
{
	/* The final two AA605 init packets are LP short writes with a zero parameter. In this
	 * path nothing reset the DDIC or removed its supplies, so the vendor setup is retained.
	 */
	if (!panel_power_command(0x15, 0x11, true, 120) || !panel_power_command(0x15, 0x29, true, 20)) {
		return false;
	}
	int32_t mode = dcs_read(0x0a, 1, true);
	panelPower.displayOn = mode == DCS_PANEL_ON;
	annibale_tl("fb panel: wake power_mode=%d confirmed=%u\n", mode, panelPower.displayOn);
	if (panelPower.displayOn) {
		dcs.canRead = true;
	}
	return panelPower.displayOn;
}
