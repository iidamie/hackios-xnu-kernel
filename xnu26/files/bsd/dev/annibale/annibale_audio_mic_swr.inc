/* PLQ110 VA SoundWire 2.0, APPS EE1. Offsets follow OnePlus swr-mstr-registers.h. */
enum {
	SWR_HW_VERSION = 0x0000, SWR_COMP_CFG = 0x0004, SWR_COMP_SW_RESET = 0x0008,
	SWR_LINK_MANAGER = 0x0018,
	SWR_COMP_PARAMS = 0x0100, SWR_FIFO_CFG = 0x0314, SWR_ENUM_CFG = 0x0500,
	SWR_ENUM_ID = 0x0530, SWR_FRAME = 0x101c, SWR_MCP_BUS_CTRL = 0x1044, SWR_MCP_CFG = 0x1048,
	SWR_MCP_STATUS = 0x104c, SWR_SLV_STATUS = 0x1090,
	SWR_IRQ_STATUS = 0x5000, SWR_IRQ_EN = 0x5004, SWR_IRQ_CLEAR = 0x5008,
	SWR_FIFO_WR = 0x5020, SWR_FIFO_RD = 0x5024, SWR_FIFO_DATA = 0x5040,
	SWR_FIFO_STATUS = 0x5050, SWR_CLK_CTRL = 0x5060, SWR_LINK_STATUS = 0x5064,
	SWR_BROADCAST_DONE = 0x400, SWR_CMD_ERRORS = 0x2f0, SWR_IRQ_MASK = 0x1dfdfd,
	SWR_CMD_IGNORED_AND_EXEC_CONTINUED = 0x80000,
	SWR_SCP_CONTROL = 0x44, SWR_SCP_FRAME = 0x60, SWR_SCP_HOST_CLK_DIV2 = 0xe0,
	SWR_DP_CONTROL = 0x102, SWR_DP_CHANNELS = 0x120,
	SWR_BROADCAST_DEVICE = 15, SWR_SPECIAL_COMMAND = 15,
	SWR_VERSION_2 = 0x02000000, SWR_BANK_STRIDE = 0x40,
};

#define SWR_WCD939X_TX_ID   UINT64_C(0x0e01170223)
#define SWR_BUS_RATE        9600000u
#define SWR_SYNC_RATE       4000u
#define SWR_FRAME_ROWS      50u
#define SWR_FRAME_ROW_CODE  8u

static unsigned swr_slave, swr_id;
static bool swr_claimed, swr_ports_changed;

static void
swr_clear(uint32_t flags)
{
	mic_write(MIC_SWR, SWR_IRQ_CLEAR, flags);
	mic_write(MIC_SWR, SWR_IRQ_CLEAR, 0);
}

static bool
swr_wait(uint16_t reg, uint32_t mask, uint32_t value, unsigned ms)
{
	for (unsigned elapsed = 0; elapsed < ms * 10; elapsed++) {
		if ((mic_read(MIC_SWR, reg) & mask) == value) return true;
		delay_for_interval(100, NSEC_PER_USEC);
	}
	return false;
}

static bool
swr_command_status(uint16_t reg)
{
	uint32_t status = mic_read(MIC_SWR, SWR_IRQ_STATUS);
	if (status & SWR_CMD_IGNORED_AND_EXEC_CONTINUED) {
		/* The stock VA driver sees this even on successful bank switches.
		 * Allow the hardware to settle before acknowledging it. Each transfer
		 * still has to pass FIFO, reply, register or bank verification. */
		delay_for_interval(3500, NSEC_PER_USEC);
		status |= mic_read(MIC_SWR, SWR_IRQ_STATUS);
		swr_clear(SWR_CMD_IGNORED_AND_EXEC_CONTINUED);
	}
	uint32_t fault = status & SWR_CMD_ERRORS;
	if (!fault) return true;
	say("VA SoundWire command %#x error %#x\n", reg, fault);
	swr_clear(fault);
	return false;
}

static uint32_t
swr_command(uint16_t reg, unsigned device, unsigned id, unsigned value)
{
	return reg | (id << 16) | (device << 20) | (value << 24);
}

static bool
swr_write_command(uint16_t reg, uint8_t value, unsigned device, unsigned id)
{
	if (!swr_command_status(reg) || !swr_wait(SWR_FIFO_STATUS, 0x1f00, 0, 10)) return false;
	bool special = id == SWR_SPECIAL_COMMAND;
	if (special) swr_clear(SWR_BROADCAST_DONE);
	mic_write(MIC_SWR, SWR_FIFO_WR, swr_command(reg, device, id, value));
	if (special) {
		if (!swr_wait(SWR_IRQ_STATUS, SWR_BROADCAST_DONE, SWR_BROADCAST_DONE, 200)) {
			say("VA SoundWire broadcast %#x timed out, IRQ %#x FIFO %#x\n",
			    reg, mic_read(MIC_SWR, SWR_IRQ_STATUS), mic_read(MIC_SWR, SWR_FIFO_STATUS));
			return false;
		}
		swr_clear(SWR_BROADCAST_DONE);
	} else {
		delay_for_interval(155, NSEC_PER_USEC);
		if (!swr_wait(SWR_FIFO_STATUS, 0x1f00, 0, 10)) return false;
	}
	return swr_command_status(reg);
}

static bool
swr_read_byte(uint16_t reg, uint8_t *value)
{
	if (!swr_command_status(reg) || !swr_wait(SWR_FIFO_STATUS, 0x1f00, 0, 10)) return false;
	unsigned id = swr_id++ % SWR_SPECIAL_COMMAND;
	mic_write(MIC_SWR, SWR_FIFO_RD, swr_command(reg, swr_slave, id, 1));
	for (unsigned elapsed = 0; elapsed < 100; elapsed++) {
		if (!swr_command_status(reg)) return false;
		if (mic_read(MIC_SWR, SWR_FIFO_STATUS) & 0x1f0000) {
			uint32_t word = mic_read(MIC_SWR, SWR_FIFO_DATA);
			if (((word >> 8) & 0xf) == id) {
				*value = (uint8_t)word;
				return true;
			}
		}
		delay_for_interval(100, NSEC_PER_USEC);
	}
	return false;
}

static uint32_t
swr_frame(unsigned columns, unsigned code)
{
	unsigned ssp = (2 * SWR_BUS_RATE) / (SWR_FRAME_ROWS * columns * SWR_SYNC_RATE);
	return ((ssp - 1) << 16) | SWR_FRAME_ROW_CODE | code;
}

static bool
swr_start(void)
{
	uint32_t version = mic_read(MIC_SWR, SWR_HW_VERSION);
	uint32_t params = mic_read(MIC_SWR, SWR_COMP_PARAMS);
	unsigned devices = (params >> 20) & 0xf;
	if ((version >> 24) != (SWR_VERSION_2 >> 24) || !(params & 0x7c00) || !devices ||
	    (mic_read(MIC_SWR, SWR_COMP_CFG) & 1)) {
		say("VA SoundWire unavailable version=%#x params=%#x\n", version, params);
		return false;
	}
	swr_claimed = true;
	swr_slave = swr_id = 0;
	/* OnePlus swrm_runtime_resume resets the controller on first clock enable.
	 * Disabling COMP_CFG and resetting the codec can leave master bank, FIFO
	 * and enumerator state from the previous session. The reset registers take
	 * commands, with completion checked through the fresh link and enumeration. */
	mic_write(MIC_SWR, SWR_COMP_SW_RESET, 1);
	mic_write(MIC_SWR, SWR_COMP_SW_RESET, 1);
	mic_write(MIC_SWR, SWR_MCP_BUS_CTRL, 1);
	if (!mic_update(MIC_SWR, SWR_FRAME, 0x00ff07ff, swr_frame(2, 0)) ||
	    !mic_update(MIC_SWR, SWR_ENUM_CFG, 1, 1) ||
	    !mic_update(MIC_SWR, SWR_MCP_CFG, 0x3e0000, 0x3e0000) ||
	    !mic_update(MIC_SWR, SWR_FIFO_CFG, 0x800000ff, 0x80000003) ||
	    !mic_update(MIC_SWR, SWR_LINK_MANAGER, 0x3, 1) ||
	    !mic_update(MIC_SWR, SWR_COMP_CFG, 0x03, 0x02) ||
	    !mic_update(MIC_SWR, SWR_IRQ_EN, SWR_IRQ_MASK, 0)) return false;
	swr_clear(UINT32_MAX);
	if (!mic_update(MIC_SWR, SWR_COMP_CFG, 1, 1)) return false;
	mic_write(MIC_SWR, SWR_CLK_CTRL, 1); /* Resume command. Completion is LINK_STATUS. */
	if (!swr_wait(SWR_LINK_STATUS, 1, 1, 50)) {
		say("VA SoundWire link start timed out, link=%#x MCP=%#x IRQ=%#x\n",
		    mic_read(MIC_SWR, SWR_LINK_STATUS), mic_read(MIC_SWR, SWR_MCP_STATUS), mic_read(MIC_SWR, SWR_IRQ_STATUS));
		return false;
	}
	uint64_t last_id = 0;
	for (unsigned retry = 0; retry < 100; retry++) {
		uint32_t status = mic_read(MIC_SWR, SWR_SLV_STATUS);
		for (unsigned i = 1; i <= devices; i++) {
			unsigned state = (status >> (i * 2)) & 3u;
			if (state != 1 && state != 2) continue;
			uint32_t lo = mic_read(MIC_SWR, SWR_ENUM_ID + 8 * i);
			uint32_t hi = mic_read(MIC_SWR, SWR_ENUM_ID + 8 * i + 4) & 0xffffu;
			uint64_t id = ((uint64_t)hi << 32) | lo;
			if (id != SWR_WCD939X_TX_ID) {
				last_id = id;
				continue;
			}
			swr_slave = i;
			return true;
		}
		delay_for_interval(1, NSEC_PER_MSEC);
	}
	say("WCD939x TX enumeration timed out, VA slave status=%#x last other ID=%#llx\n",
	    mic_read(MIC_SWR, SWR_SLV_STATUS), (unsigned long long)last_id);
	return false;
}

static bool
swr_stop(void)
{
	if (!swr_claimed) return true;
	/* swrm_clk_pause requests MCP clock pause before disabling the master. */
	if (mic_read(MIC_SWR, SWR_COMP_CFG) & 1) {
		if (!mic_update(MIC_SWR, SWR_MCP_CFG, 2, 2) || !mic_update(MIC_SWR, SWR_COMP_CFG, 1, 0)) return false;
	}
	if (!swr_wait(SWR_LINK_STATUS, 1, 0, 50)) {
		say("VA SoundWire link stop timed out, link=%#x\n", mic_read(MIC_SWR, SWR_LINK_STATUS));
		return false;
	}
	swr_claimed = false;
	return true;
}

static bool
swr_write_checked(uint16_t reg, uint8_t value, uint8_t mask)
{
	uint8_t actual;
	return swr_write_command(reg, value, swr_slave, swr_id++ % SWR_SPECIAL_COMMAND) &&
	    swr_read_byte(reg, &actual) &&
	    (actual & mask) == (value & mask);
}

static bool
swr_port_config(unsigned bank, bool enable)
{
	/* HiFi ADC channel rate equals the 9.6 MHz bus rate, so SI is 2 - 1. */
	const uint8_t interval = 1;
	for (unsigned i = 0; i < PLQ110_MIC_CHANNELS; i++) {
		const struct plq110_mic_channel *route = &plq110_handset_mic[i];
		unsigned slave = SWR_DP_CHANNELS + 0x100 * route->codec_port + 0x10 * bank;
		unsigned master = 0x1024 + 0x100 * route->master_port + SWR_BANK_STRIDE * bank;
		uint8_t channels = enable ? route->codec_mask : 0;
		if (!swr_write_checked(slave, channels, 0xff)) return false;
		if (enable) {
			if (!swr_write_checked(slave + 2, interval, 0xff) ||
			    !swr_write_checked(slave + 3, 0, 0xff) ||
			    !swr_write_checked(slave + 4, route->swr_offset, 0xff) ||
			    !swr_write_checked(slave + 5, 0, 0xff) ||
			    !swr_write_checked(slave + 8, route->swr_lane, 0x07) ||
			    !swr_write_checked(SWR_DP_CONTROL + 0x100 * route->codec_port, 0, 0x0f) ||
			    !mic_update(MIC_SWR, master + 0x04, 0x07, route->swr_lane) ||
			    !mic_update(MIC_SWR, master + 0x18, 0xff, 0)) return false;
			/* The TX port's default HCTRL returns zero on readback, as noted
			 * by upstream HakiOS. Program the OnePlus full-row setting and
			 * verify the channel configuration and bank activation below. */
			mic_write(MIC_SWR, master + 0x10, 0xf0);
		}
		uint32_t cfg = enable ? ((uint32_t)route->master_mask << 24) | ((uint32_t)route->swr_offset << 8) | interval : 0;
		if (!mic_update(MIC_SWR, master, UINT32_MAX, cfg)) return false;
	}
	return true;
}

static bool
swr_set_ports(bool enable)
{
	unsigned bank = (mic_read(MIC_SWR, SWR_MCP_STATUS) & 1) ^ 1;
	uint32_t frame = enable ? swr_frame(16, 7) : swr_frame(2, 0);
	if (enable) {
		/* The PLQ110 sends an ordinary broadcast to divide the host clock
		 * in the target bank before programming the WCD939x data ports. */
		uint16_t reg = SWR_SCP_HOST_CLK_DIV2 + 0x10 * bank;
		uint8_t clock;
		swr_ports_changed = true;
		if (!swr_write_command(reg, 1, SWR_BROADCAST_DEVICE, swr_id++ % SWR_SPECIAL_COMMAND) ||
		    !swr_read_byte(reg, &clock) || !(clock & 1)) {
			say("VA SoundWire bank %u host clock divider did not latch\n", bank);
			return false;
		}
	}
	if (!swr_port_config(bank, enable) ||
	    !mic_update(MIC_SWR, SWR_FRAME + SWR_BANK_STRIDE * bank, 0x00ff07ff, frame) ||
	    !swr_write_command(SWR_SCP_FRAME + 0x10 * bank, (uint8_t)frame,
	    SWR_BROADCAST_DEVICE, SWR_SPECIAL_COMMAND) ||
	    !swr_wait(SWR_MCP_STATUS, 1, bank, 10)) return false;
	uint8_t slave_status;
	if (!swr_read_byte(SWR_SCP_CONTROL, &slave_status) || ((slave_status >> 6) & 1) != bank) return false;
	if (!swr_port_config(bank ^ 1, enable)) return false;
	if (!enable) swr_ports_changed = false;
	return true;
}
