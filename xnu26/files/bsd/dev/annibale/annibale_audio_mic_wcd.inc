/* PLQ110 WCD939x capture widgets. The VA SoundWire master owns the TX slave. */
enum {
	WCD_BIAS = 0x3001, WCD_TX_CH1 = 0x300e, WCD_TX_CH2 = 0x300f, WCD_TX_CH4 = 0x3011,
	WCD_MICB1 = 0x3022, WCD_MICB4 = 0x3026, WCD_VBG_FINE_ADJ = 0x3029,
	WCD_MICB1_FILTER = 0x306b, WCD_MICB2_FILTER = 0x306e, WCD_MICB3_FILTER = 0x3071, WCD_MICB4_FILTER = 0x3074,
	WCD_MICB1_LDO = 0x306c, WCD_MICB2_LDO = 0x306f, WCD_MICB3_LDO = 0x3072, WCD_MICB4_LDO = 0x3075,
	WCD_TEST_BLK_EN2 = 0x308f, WCD_TXFE_STG2MAIN_ULP = 0x31df, WCD_TXFE_STG2CASC_ULP = 0x31e1,
	WCD_TX12_MUX = 0x3127, WCD_TX34_MUX = 0x3128,
	WCD_CHIP_ID1 = 0x3402, WCD_CLK_RATE = 0x3405, WCD_ANA_CLK = 0x3408, WCD_DIG_CLK = 0x3409,
	WCD_TX01_MODE = 0x3410, WCD_TX23_MODE = 0x3411, WCD_ANA_TX_CLK = 0x3417,
	WCD_REQ_CTL = 0x3457, WCD_DMIC_CTL = 0x345b,
};

static struct wcd_saved_register { uint16_t reg; uint8_t mask, previous; } wcd_saved[32];
static unsigned wcd_saved_count;

static bool
wcd_update(uint16_t reg, uint8_t mask, uint8_t value)
{
	uint8_t current;
	if (!swr_read_byte(reg, &current)) return false;
	unsigned i;
	for (i = 0; i < wcd_saved_count; i++) if (wcd_saved[i].reg == reg) break;
	if (i == wcd_saved_count) {
		if (i == sizeof(wcd_saved) / sizeof(wcd_saved[0])) return false;
		wcd_saved[i] = (struct wcd_saved_register){ .reg = reg };
		wcd_saved_count++;
	}
	struct wcd_saved_register *saved = &wcd_saved[i];
	saved->previous |= current & (mask & ~saved->mask);
	saved->mask |= mask;
	uint8_t next = (current & ~mask) | (value & mask);
	if (current == next || swr_write_checked(reg, next, mask)) return true;
	say("WCD939x register %#x rejected %#x (mask %#x)\n", reg, value, mask);
	return false;
}

static bool
wcd_restore(void)
{
	while (wcd_saved_count) {
		const struct wcd_saved_register *reg = &wcd_saved[wcd_saved_count - 1];
		uint8_t current;
		if (!swr_read_byte(reg->reg, &current) || !swr_write_checked(reg->reg,
		    (current & ~reg->mask) | reg->previous, reg->mask)) return false;
		wcd_saved_count--;
	}
	return true;
}

static bool
wcd_prepare_analog(void)
{
	uint8_t id;
	if (!swr_read_byte(WCD_CHIP_ID1, &id)) return false;
	/* GPIO reset discards the component initialization Android does at bind.
	 * Restore the analog trims and microphone bias circuit for this codec. */
	if (id == 1 && !wcd_update(WCD_VBG_FINE_ADJ, 0xff, 0xa5)) return false;
	if (!wcd_update(WCD_BIAS, 0xc0, 0xc0)) return false;
	delay_for_interval(10, NSEC_PER_MSEC);
	return wcd_update(WCD_BIAS, 0x40, 0) && wcd_update(WCD_DMIC_CTL, 0x02, 0x02) &&
	    wcd_update(WCD_TXFE_STG2MAIN_ULP, 0x1f, 0x08) && wcd_update(WCD_TXFE_STG2CASC_ULP, 0xff, 0x14) &&
	    wcd_update(WCD_MICB1_FILTER, 0xe0, 0xe0) && wcd_update(WCD_MICB2_FILTER, 0xe0, 0xe0) &&
	    wcd_update(WCD_MICB3_FILTER, 0xe0, 0xe0) && wcd_update(WCD_MICB4_FILTER, 0xe0, 0xe0) &&
	    wcd_update(WCD_TEST_BLK_EN2, 0x01, 0);
}

static bool
wcd_prepare_route(void)
{
	/* PLQ110 clears all four ADC selectors before enabling handset-mic.
	 * The reset pairs (0x11, 0x23) also select AMIC2 and AMIC4. Own both
	 * selectors in each pair for the session and preserve the spare bits. */
	return wcd_prepare_analog() &&
	    wcd_update(WCD_TX12_MUX, 0x3f, 1) && /* CH1_AMIC1, CH2 disabled */
	    wcd_update(WCD_TX34_MUX, 0x3f, 4u << 3) && /* CH3 disabled, CH4_AMIC5 */
	    wcd_update(WCD_TX_CH1, 0x1f, 0) && wcd_update(WCD_TX_CH4, 0x1f, 0);
}

static bool
wcd_enable_bias(void)
{
	/* Both biases use (2700 mV - 1000 mV) / 50 mV, then enable. */
	uint8_t bias = 0x40 | ((2700 - 1000) / 50);
	/* OnePlus MICB_ENABLE: clock the bias circuit and set all four LDO
	 * driver fields before connecting either external microphone bias. */
	if (!wcd_update(WCD_DIG_CLK, 0xf0, 0xf0) || !wcd_update(WCD_ANA_CLK, 0x10, 0x10) ||
	    !wcd_update(WCD_ANA_TX_CLK, 0x01, 0x01) ||
	    !wcd_update(WCD_MICB1_LDO, 0x07, 1) || !wcd_update(WCD_MICB2_LDO, 0x07, 1) ||
	    !wcd_update(WCD_MICB3_LDO, 0x07, 1) || !wcd_update(WCD_MICB4_LDO, 0x07, 1) ||
	    !wcd_update(WCD_MICB1, 0xff, bias) || !wcd_update(WCD_MICB4, 0xff, bias)) return false;
	delay_for_interval(1, NSEC_PER_MSEC);
	return true;
}

static bool
wcd_start_adc(void)
{
	if (!wcd_update(WCD_ANA_CLK, 0x08, 0x08) ||
	    !wcd_update(WCD_REQ_CTL, 0x02, 0x02) || /* FS_RATE_4P8 */
	    !wcd_update(WCD_REQ_CTL, 0x01, 0) || /* NO_NOTCH */
	    !wcd_update(WCD_TX_CH2, 0x40, 0x40) || !wcd_update(WCD_TX01_MODE, 0x0f, 0x01) ||
	    !wcd_update(WCD_TX_CH2, 0x40, 0) ||
	    !wcd_update(WCD_TX_CH4, 0x20, 0x20) || !wcd_update(WCD_TX23_MODE, 0xf0, 0x10) ||
	    !wcd_update(WCD_TX_CH4, 0x20, 0) ||
	    !wcd_update(WCD_CLK_RATE, 0xff, 0)) return false; /* 9.6 MHz in both banks */
	return swr_set_ports(true);
}
