/*
 * PLQ110 dual TFA986x speaker amplifiers on QUP hub I2C4, GPIO72/73.
 * Channels 0/1 use addresses 0x34/0x35 and reset GPIO164/2.
 * TFA register sequencing from the REDMI K90 HakiOS kernel (80ace49).
 * Board wiring and speaker profile from the PLQ110 port (89072c1).
 */

#include <kern/clock.h>
#include <kern/locks.h>
#include <libkern/libkern.h>
#include <mach/mach_types.h>
#include <pexpert/pexpert.h>
#include <sys/annibale_audio.h>
#include "ace6_audio.h"
#include <sys/annibale_rpmh.h>
#include <sys/systm.h>
#include <vm/memory_types.h>

extern vm_offset_t ml_io_map_unmappable(vm_offset_t phys_addr, vm_size_t size, unsigned int flags);

extern void hakios_tl(const char *format, ...) __printflike(1, 2);
#define say(...) hakios_tl("ace6-amp: " __VA_ARGS__)

#define TLMM_PHYS               0x0f100000UL
#define TLMM_SIZE               0x00150000UL

#define PIN_SDA                 72u
#define PIN_SCL                 73u



#define PIN_RST_BOT             2u
#define PIN_RST_TOP             164u

#define GPIO_CFG(p)             (tlmm_base + 0x1000UL * (p))
#define GPIO_IO(p)              (tlmm_base + 0x1000UL * (p) + 4UL)

/* Known I2C 7-bit slave addresses */
#define TFA_ADDR_TOP            0x34u
#define TFA_ADDR_BOT            0x35u

/* Nominal DC impedance from the PLQ110 port, in milliohms. */
#define TFA_CAL_TOP_MOHM        6000u
#define TFA_CAL_BOT_MOHM        6000u

/* TFA9865 / TFA9866 (tfa_family = 2) registers & bitfields (bf = (reg<<8) | (pos<<4) | (width-1)) */
#define TFA6X_REG_SYS_CONTROL0  0x00u
#define TFA6X_REG_SYS_CONTROL1  0x01u
#define TFA6X_REG_SYS_CONTROL2  0x02u
#define TFA6X_REG_REV           0x03u
#define TFA6X_REG_CLOCK_GATING  0x04u
#define TFA6X_REG_TYPE_BITS     0x06u
#define TFA6X_REG_HIDDEN_KEY    0x0fu
#define TFA6X_REG_STATUS_FLAGS0 0x10u
#define TFA6X_REG_STATUS_FLAGS1 0x11u
#define TFA6X_REG_SYS_STATUS0   0x12u
#define TFA6X_REG_AUDIO_CTRL      0x51u
#define TFA6X_REG_MTP_KEY2_A0   0xa0u
#define TFA6X_REG_MTP_KEY2_A1   0xa1u
#define TFA6X_REG_SWPROFIL      0xe0u
#define TFA6X_REG_MTP0          0xf0u
#define TFA6X_REG_KEY1_CHALLENGE 0xfbu

#define TFA6X_BF_PWDN           0x0000u /* reg 0x00[0]: 1 = powerdown, 0 = powerup */
#define TFA6X_BF_I2CR           0x0010u /* reg 0x00[1]: I2C register reset */
#define TFA6X_BF_AMPE           0x0030u /* reg 0x00[3]: Amplifier enable */
#define TFA6X_BF_DCA            0x0040u /* reg 0x00[4]: DC-DC boost enable */
#define TFA6X_BF_MANSCONF       0x0120u /* reg 0x01[2]: I2C configuration complete */
#define TFA6X_BF_AUDFS          0x0203u /* reg 0x02[3:0]: sample rate (8 = 48 kHz) */
#define TFA6X_BF_CSKIP_SAVE     0x0255u /* reg 0x02[10:5]: clock skip field preserved on reset */
#define TFA6X_BF_OPEN_PROTECT   0x0460u /* reg 0x04[6]: internal clock gate during OTP load */
#define TFA6X_BF_REV_HI2        0x0687u /* reg 0x06[15:8]: extended silicon revision bits */
#define TFA6X_BF_CLKS           0x1100u /* reg 0x11[0]: PLL & clocks stable on BCLK */
#define TFA6X_BF_MANSTATE       0x1203u /* reg 0x12[3:0]: manager state (0=pwdn, 1=wait_cfg, 6=mute, 9=op) */
#define TFA6X_BF_INIT_DONE      0x9000u /* reg 0x90[0]: post-I2CR init latch */
#define TFA6X_BF_SWPROFIL       0xe00fu /* reg 0xe0[15:0]: software profile marker */
#define TFA6X_BF_SWVSTEP        0xe10fu /* reg 0xe1[15:0]: software vstep marker */
#define TFA6X_BF_OTP_F0_9       0xf090u /* reg 0xf0[9] */
#define TFA6X_BF_OTP_F3_11      0xf3b1u /* reg 0xf3[12:11] */
#define TFA6X_BF_OTP_F4_15      0xf4f0u /* reg 0xf4[15] */

enum amp_type {
	AMP_TYPE_UNKNOWN = 0,
	AMP_TYPE_TFA986X,
};

struct tfa_reg_val {
	uint8_t  reg;
	uint16_t val;
};

struct tfa_bf_val {
	uint16_t bf;
	uint16_t val;
};

static vm_offset_t tlmm_base;
extern void ml_io_unmap(vm_offset_t, vm_size_t);
static const unsigned amp_pins[] = { PIN_SDA, PIN_SCL, PIN_RST_TOP, PIN_RST_BOT };
static uint32_t amp_pin_cfg[4], amp_pin_out[4];
static enum amp_type detected_amp = AMP_TYPE_UNKNOWN;
enum amp_power_state {
	AMP_POWER_OFF,
	AMP_POWER_ON,
	AMP_POWER_UNKNOWN,
};
static enum amp_power_state power_state = AMP_POWER_UNKNOWN;
static bool amp_bus_online = false;
static bool amp_ldo_voted = false;
static bool tfa_rst_deassert_high = true;
static uint32_t tfa_ext_rev[2];
static uint8_t addr_top = TFA_ADDR_TOP;
static uint8_t addr_bot = TFA_ADDR_BOT;
static uint32_t current_below_eighths = 18 * 8; /* -18 dB default safe level */
static bool current_muted = false;

static lck_grp_t *amp_lock_grp;
static lck_mtx_t *amp_lock;

bool annibale_i2c_xfer(uint8_t addr, const uint8_t *wbuf, size_t wlen, uint8_t *rbuf, size_t rlen);
bool annibale_audio_amp_set_volume(uint32_t below_eighths_db, bool muted);
bool annibale_audio_amp_probe(void);
bool annibale_audio_amp_power(bool enable);
void annibale_audio_amp_status(const char *when);

/* ---- Silicon errata tables from tfa986x_specific & tfa9865_specific -------------------------- */

static const struct tfa_reg_val tfa6x_errata_a[] = {
	{ 0x00, 0xf241 }, { 0x02, 0x0628 }, { 0x50, 0xc000 }, { 0x5a, 0x5f5e },
	{ 0x5b, 0x74e2 }, { 0x5c, 0x302b }, { 0x5f, 0x00a0 }, { 0x62, 0x05c4 },
	{ 0x63, 0x80d4 }, { 0x67, 0x0626 }, { 0x68, 0x0820 }, { 0x74, 0x60f0 },
	{ 0x75, 0x0e00 }, { 0x76, 0xbf00 }, { 0x78, 0x0001 }, { 0x7c, 0x10f2 },
	{ 0xcf, 0x2cd7 }, { 0xd7, 0x1000 }, { 0xdd, 0x0036 },
};

static const struct tfa_reg_val tfa6x_errata_b[] = {
	{ 0x00, 0xf241 }, { 0x02, 0x0628 }, { 0x50, 0xc000 }, { 0x5a, 0x5f4c },
	{ 0x5b, 0x74e2 }, { 0x5c, 0x302b }, { 0x5f, 0x00a0 }, { 0x62, 0x05c4 },
	{ 0x63, 0x80d4 }, { 0x67, 0x0066 }, { 0x68, 0x0820 }, { 0x74, 0x60f0 },
	{ 0x75, 0x0e00 }, { 0x78, 0x0001 }, { 0x7c, 0x10f2 }, { 0xcf, 0x2cd7 },
	{ 0xd7, 0x1000 }, { 0xdd, 0x0036 },
};

static const struct tfa_reg_val tfa6x_errata_c[] = {
	{ 0x00, 0xf241 }, { 0x02, 0x0628 }, { 0x08, 0x009a }, { 0x50, 0xc000 },
	{ 0x54, 0xe0e0 }, { 0x5a, 0x5f5e }, { 0x5b, 0x74e2 }, { 0x5c, 0xb02b },
	{ 0x5f, 0x00a0 }, { 0x62, 0x0684 }, { 0x63, 0x80d4 }, { 0x65, 0x0c58 },
	{ 0x67, 0x006e }, { 0x68, 0x0820 }, { 0x69, 0x0119 }, { 0x74, 0x6028 },
	{ 0x75, 0x1daa }, { 0x78, 0x0001 }, { 0x7c, 0x1072 }, { 0xdd, 0x01b6 },
};

static const struct tfa_reg_val tfa6x_errata_d[] = {
	{ 0x00, 0xf241 }, { 0x02, 0x0628 }, { 0x50, 0xc000 }, { 0x5a, 0x5f5e },
	{ 0x5b, 0x74e2 }, { 0x5c, 0x302b }, { 0x5f, 0x00a0 }, { 0x62, 0x05c4 },
	{ 0x63, 0x80d4 }, { 0x67, 0x0626 }, { 0x68, 0x0820 }, { 0x74, 0x60f0 },
	{ 0x75, 0x0e00 }, { 0x78, 0x0001 }, { 0x7c, 0x10f2 }, { 0xd7, 0x1000 },
	{ 0xdd, 0x0036 },
};

static const struct tfa_reg_val tfa6x_errata_e[] = {
	{ 0x00, 0xf241 }, { 0x02, 0x0628 }, { 0x50, 0xc000 }, { 0x5a, 0x5f4c },
	{ 0x5b, 0x74e2 }, { 0x5c, 0x302b }, { 0x5f, 0x00a0 }, { 0x62, 0x05c4 },
	{ 0x63, 0x80d4 }, { 0x67, 0x0066 }, { 0x68, 0x0820 }, { 0x74, 0x60f0 },
	{ 0x75, 0x0e00 }, { 0x76, 0xbf00 }, { 0x78, 0x0001 }, { 0x7c, 0x10f2 },
	{ 0xcf, 0x2cd7 }, { 0xd7, 0x1000 }, { 0xdd, 0x0036 },
};

static const struct tfa_reg_val tfa65_errata_0a[] = {
	{ 0x00, 0xca41 }, { 0x02, 0x0628 }, { 0x08, 0x0002 }, { 0x52, 0x1400 },
	{ 0x59, 0x0001 }, { 0x5a, 0x36bc }, { 0x5f, 0x0080 }, { 0x75, 0x9900 },
	{ 0xd2, 0x0000 }, { 0xda, 0x0002 },
};

static const struct tfa_reg_val tfa65_errata_0c[] = {
	{ 0x02, 0x0628 }, { 0x08, 0x01c2 }, { 0x50, 0xc000 }, { 0x62, 0x0580 },
	{ 0x63, 0x0194 }, { 0x74, 0x61a0 }, { 0x75, 0x9a00 }, { 0x78, 0x0001 },
	{ 0xd7, 0x0001 }, { 0xdd, 0x0006 },
};

static const struct tfa_reg_val tfa65_errata_3c[] = {
	{ 0x00, 0xc041 }, { 0x02, 0x0628 }, { 0x08, 0x01c2 }, { 0x50, 0xc000 },
	{ 0x5a, 0x5f5e }, { 0x5b, 0x74e2 }, { 0x5c, 0x302b }, { 0x62, 0x0580 },
	{ 0x63, 0x0194 }, { 0x68, 0x0820 }, { 0x74, 0x61a0 }, { 0x75, 0x9a00 },
	{ 0x78, 0x0001 }, { 0xd7, 0x0001 }, { 0xdd, 0x0006 },
};

/* PLQ110 tfa98xx.cnt (3a65_08) device-level & 'stereo' profile bitfields */
static const struct tfa_bf_val tfa_cnt_dev_pre[] = {
	{ 0x20c3, 2 }, { 0x2081, 3 }, { 0x20a1, 3 }, { 0x2061, 0 },
	{ 0x2050, 0 }, { 0x2140, 1 },
};

static const struct tfa_bf_val tfa_cnt_dev_post[] = {
	/* Ace 6 /odm/firmware/tfa98xx.cnt (3a65_08) device bitfields */
	{ 0x6802, 0x4 },  { 0x6842, 0x1 },  { 0x6872, 0x2 },  { 0x0256, 0x61 },
	{ 0x00a0, 0x1 },  { 0x8790, 0x0 },  { 0x5f54, 0x5 },  { 0x66e1, 0x0 },
	{ 0x6765, 0x18 }, { 0x6105, 0x2 },  { 0x6165, 0x18 }, { 0x7c05, 0x32 },
	{ 0x7c65, 0x3 },  { 0x63c1, 0x1 },  { 0xd7c0, 0x1 },  { 0x6203, 0x6 },
	{ 0x50e0, 0x1 },  { 0xd190, 0x0 },  { 0x5a13, 0x4 },  { 0x7444, 0x12 },
	{ 0x7584, 0x16 }, { 0x7687, 0xa6 }, { 0x6705, 0x21 }, { 0x0833, 0x8 },
	{ 0x50f0, 0x1 },  { 0x5b41, 0x0 },  { 0x5b62, 0x2 },  { 0x5a53, 0x9 },
	{ 0x5a91, 0x2 },  { 0x5b03, 0x9 },  { 0x5ab3, 0x1 },  { 0x5c81, 0x3 },
	{ 0x5b93, 0x0 },  { 0x5c43, 0x0 },  { 0x68a1, 0x2 },  { 0x7ce1, 0x1 },
	{ 0xc6c1, 0x0 },
};

static const struct tfa_bf_val tfa_cnt_prof_stereo[] = {
	/* Ace 6 /odm/firmware/tfa98xx.cnt speaker profile */
	{ 0x0203, 8 },    /* AUDFS = 48 kHz */
	{ 0x0256, 0x61 }, /* CSKIP / FRACTDEL */
	{ 0x2130, 1 },    /* TDM sink enable */
	{ 0x0040, 1 },    /* DCA boost enable */
	{ 0x5f54, 0x0a }, /* Ace 6 speaker gain */
	{ 0x60e1, 1 },    /* Ace 6 speaker profile 0x60[15:14] */
	{ 0x2030, 0 },    /* TDM source format */
	{ 0x7ce1, 1 },
};

/* ---- TLMM & Open-drain Software I2C ---------------------------------------------------------- */

static inline uint32_t
tlmm_rd(vm_offset_t reg)
{
	return *(volatile uint32_t *)reg;
}

static inline void
tlmm_wr(vm_offset_t reg, uint32_t val)
{
	*(volatile uint32_t *)reg = val;
	__builtin_arm_dsb(0xf);
}

static uint32_t
od_input_cfg(unsigned pin)
{
	uint32_t cfg = tlmm_rd(GPIO_CFG(pin));
	cfg = (cfg & ~0x3ffu) | 3u;
	if (cfg & (1u << 11)) {
		cfg |= (1u << 12);
	}
	return cfg;
}

static uint32_t
od_low_cfg(unsigned pin)
{
	return (od_input_cfg(pin) & ~0x1c0u) | (1u << 9) | (2u << 6);
}

static void
gpio_push_pull(unsigned pin, bool high)
{
	uint32_t cfg = tlmm_rd(GPIO_CFG(pin));
	cfg = (cfg & ~0x3ffu) | (1u << 9) | (2u << 6);
	if (cfg & (1u << 11)) {
		cfg |= (1u << 12);
	}
	tlmm_wr(GPIO_IO(pin), high ? 2u : 0u);
	tlmm_wr(GPIO_CFG(pin), cfg);
}

static bool
gpio_in(unsigned pin)
{
	return (tlmm_rd(GPIO_IO(pin)) & 1u) != 0;
}

static void
gpio_init_once(void)
{
	if (tlmm_base == 0) {
		tlmm_base = ml_io_map_unmappable(TLMM_PHYS, TLMM_SIZE, VM_WIMG_IO);
		if (!tlmm_base) return;
		for (unsigned i = 0; i < sizeof(amp_pins) / sizeof(amp_pins[0]); i++) {
			amp_pin_cfg[i] = tlmm_rd(GPIO_CFG(amp_pins[i]));
			amp_pin_out[i] = tlmm_rd(GPIO_IO(amp_pins[i])) & 2u;
		}
		if (amp_lock_grp == NULL) {
			amp_lock_grp = lck_grp_alloc_init("annibale-amp", LCK_GRP_ATTR_NULL);
			amp_lock = lck_mtx_alloc_init(amp_lock_grp, LCK_ATTR_NULL);
		}
		tlmm_wr(GPIO_IO(PIN_SDA), 0);
		tlmm_wr(GPIO_IO(PIN_SCL), 0);
		tlmm_wr(GPIO_CFG(PIN_SDA), od_input_cfg(PIN_SDA));
		tlmm_wr(GPIO_CFG(PIN_SCL), od_input_cfg(PIN_SCL));
	}
}

static void
amp_ensure_ldo(void)
{
	if (!amp_ldo_voted) {
		amp_ldo_voted = annibale_rpmh_regulator("ldob15", 1800u, true, ANNIBALE_RPMH_MODE_HPM);
		if (amp_ldo_voted) {
			delay_for_interval(2, NSEC_PER_MSEC);
		}
	}
}

static void
i2c_delay(void)
{
	delay_for_interval(4, NSEC_PER_USEC);
}

static bool
i2c_scl_high(void)
{
	tlmm_wr(GPIO_CFG(PIN_SCL), od_input_cfg(PIN_SCL));
	for (unsigned i = 0; i < 250; i++) {
		if (gpio_in(PIN_SCL)) {
			i2c_delay();
			return true;
		}
		delay_for_interval(1, NSEC_PER_USEC);
	}
	return gpio_in(PIN_SCL);
}

static void
i2c_scl_low(void)
{
	tlmm_wr(GPIO_IO(PIN_SCL), 0);
	tlmm_wr(GPIO_CFG(PIN_SCL), od_low_cfg(PIN_SCL));
	i2c_delay();
}

static void
i2c_sda_set(bool high)
{
	if (high) {
		tlmm_wr(GPIO_CFG(PIN_SDA), od_input_cfg(PIN_SDA));
	} else {
		tlmm_wr(GPIO_IO(PIN_SDA), 0);
		tlmm_wr(GPIO_CFG(PIN_SDA), od_low_cfg(PIN_SDA));
	}
}

static bool
i2c_bus_recover_and_check(void)
{
	i2c_sda_set(true);
	(void)i2c_scl_high();
	i2c_delay();
	if (gpio_in(PIN_SDA) && gpio_in(PIN_SCL)) {
		return true;
	}
	for (unsigned i = 0; i < 9; i++) {
		i2c_scl_low();
		i2c_sda_set(true);
		(void)i2c_scl_high();
		if (gpio_in(PIN_SDA)) {
			break;
		}
	}
	i2c_sda_set(false);
	i2c_delay();
	(void)i2c_scl_high();
	i2c_sda_set(true);
	i2c_delay();
	return gpio_in(PIN_SDA) && gpio_in(PIN_SCL);
}

static bool
i2c_start(void)
{
	i2c_sda_set(true);
	if (!i2c_scl_high() || !gpio_in(PIN_SDA)) {
		return false;
	}
	i2c_sda_set(false);
	i2c_delay();
	i2c_scl_low();
	return true;
}

static bool
i2c_stop(void)
{
	i2c_sda_set(false);
	i2c_delay();
	bool clocked = i2c_scl_high();
	i2c_sda_set(true);
	i2c_delay();
	return clocked;
}

static bool
i2c_write_byte(uint8_t byte)
{
	for (int bit = 7; bit >= 0; bit--) {
		i2c_sda_set(((byte >> bit) & 1) != 0);
		i2c_delay();
		if (!i2c_scl_high()) {
			i2c_scl_low();
			return false;
		}
		i2c_scl_low();
	}
	i2c_sda_set(true);
	i2c_delay();
	if (!i2c_scl_high()) {
		i2c_scl_low();
		return false;
	}
	bool ack = !gpio_in(PIN_SDA);
	i2c_scl_low();
	return ack;
}

static bool
i2c_read_byte(bool send_ack, uint8_t *value)
{
	uint8_t byte = 0;
	i2c_sda_set(true);
	for (int bit = 7; bit >= 0; bit--) {
		i2c_delay();
		if (!i2c_scl_high()) {
			i2c_scl_low();
			return false;
		}
		if (gpio_in(PIN_SDA)) {
			byte |= (uint8_t)(1u << bit);
		}
		i2c_scl_low();
	}
	i2c_sda_set(!send_ack);
	i2c_delay();
	bool clocked = i2c_scl_high();
	i2c_scl_low();
	i2c_sda_set(true);
	if (!clocked) {
		return false;
	}
	*value = byte;
	return true;
}

bool
annibale_i2c_xfer(uint8_t addr, const uint8_t *wbuf, size_t wlen, uint8_t *rbuf, size_t rlen)
{
	bool ok = false;

	gpio_init_once();
	lck_mtx_lock(amp_lock);
	if (!i2c_start()) {
		goto out;
	}
	ok = true;
	if (wlen > 0 || rlen == 0) {
		ok = i2c_write_byte((uint8_t)(addr << 1));
		for (size_t i = 0; ok && i < wlen; i++) {
			ok = i2c_write_byte(wbuf[i]);
		}
		if (ok && rlen > 0 && !i2c_start()) {
			ok = false;
		}
	}
	if (ok && rlen > 0) {
		ok = i2c_write_byte((uint8_t)((addr << 1) | 1u));
		for (size_t i = 0; ok && i < rlen; i++) {
			ok = i2c_read_byte(i + 1 < rlen, &rbuf[i]);
		}
	}
	bool stopped = i2c_stop();
	ok = ok && stopped;
out:
	lck_mtx_unlock(amp_lock);
	return ok;
}

static bool
amp_reg_read16(uint8_t addr, uint8_t reg, uint16_t *val)
{
	uint8_t buf[2] = { 0, 0 };
	if (!annibale_i2c_xfer(addr, &reg, 1, buf, 2)) {
		return false;
	}
	*val = (uint16_t)(((uint16_t)buf[0] << 8) | buf[1]);
	return true;
}

static bool
amp_reg_write16(uint8_t addr, uint8_t reg, uint16_t val)
{
	uint8_t buf[3] = { reg, (uint8_t)(val >> 8), (uint8_t)(val & 0xffu) };
	return annibale_i2c_xfer(addr, buf, 3, NULL, 0);
}

/* ---- TFA9865 / TFA9866 Bitfield & Startup Engine --------------------------------------------- */

static bool
tfa_get_bf(uint8_t addr, uint16_t bf, uint16_t *value)
{
	uint8_t reg = (uint8_t)(bf >> 8);
	unsigned pos = (bf >> 4) & 0x0fu;
	unsigned width = (bf & 0x0fu) + 1u;
	uint16_t raw = 0;
	if (!amp_reg_read16(addr, reg, &raw)) {
		return false;
	}
	uint32_t field_mask = (width >= 16u) ? 0xffffu : ((1u << width) - 1u);
	*value = (uint16_t)((raw >> pos) & field_mask);
	return true;
}

static bool
tfa_wait_manstate(uint8_t addr, uint16_t minimum)
{
	for (unsigned i = 0; i < 50; i++) {
		uint16_t state = 0;
		if (!tfa_get_bf(addr, TFA6X_BF_MANSTATE, &state)) {
			return false;
		}
		if (minimum == 0 ? state == 0 : state >= minimum) {
			return true;
		}
		delay_for_interval(1, NSEC_PER_MSEC);
	}
	return false;
}

static bool
tfa_set_bf(uint8_t addr, uint16_t bf, uint16_t val)
{
	uint8_t reg = (uint8_t)(bf >> 8);
	unsigned pos = (bf >> 4) & 0x0fu;
	unsigned width = (bf & 0x0fu) + 1u;
	uint32_t field_mask = (width >= 16u) ? 0xffffu : ((1u << width) - 1u);
	uint16_t mask = (uint16_t)(field_mask << pos);
	uint16_t cur = 0;

	if (pos == 0 && width == 16u) {
		return amp_reg_write16(addr, reg, val);
	}
	if (!amp_reg_read16(addr, reg, &cur)) {
		return false;
	}
	uint16_t next = (uint16_t)((cur & ~mask) | (((uint32_t)val & field_mask) << pos));
	return amp_reg_write16(addr, reg, next);
}

static bool
tfa_write_reg_table(uint8_t addr, const struct tfa_reg_val *tbl, size_t count)
{
	for (size_t i = 0; i < count; i++) {
		if (!amp_reg_write16(addr, tbl[i].reg, tbl[i].val)) {
			return false;
		}
	}
	return true;
}

static bool
tfa_write_bf_table(uint8_t addr, const struct tfa_bf_val *tbl, size_t count)
{
	for (size_t i = 0; i < count; i++) {
		if (!tfa_set_bf(addr, tbl[i].bf, tbl[i].val)) {
			return false;
		}
	}
	return true;
}

static bool
tfa_unlock_keys(uint8_t addr)
{
	uint16_t fb = 0;
	return amp_reg_write16(addr, TFA6X_REG_HIDDEN_KEY, 0x5a6bu) &&
	       amp_reg_read16(addr, TFA6X_REG_KEY1_CHALLENGE, &fb) &&
	       amp_reg_write16(addr, TFA6X_REG_MTP_KEY2_A0, (uint16_t)(fb ^ 0x005au)) &&
	       amp_reg_write16(addr, TFA6X_REG_HIDDEN_KEY, 0x5a6bu) &&
	       amp_reg_write16(addr, TFA6X_REG_MTP_KEY2_A1, 0x005au);
}

static bool
tfa986x_apply_specific(uint8_t addr, uint16_t rev_reg, uint16_t base_rev, uint32_t *revision)
{
	if (!tfa_set_bf(addr, TFA6X_BF_PWDN, 0) ||
	    !tfa_set_bf(addr, TFA6X_BF_OPEN_PROTECT, 0) || !tfa_wait_manstate(addr, 1)) {
		return false;
	}
	uint32_t ext_rev = base_rev;
	bool applied = false;
	if ((rev_reg & 0xffu) == 0x65u) {
		if (!tfa_unlock_keys(addr)) {
			return false;
		}
		if (base_rev == 0x0a65u || base_rev == 0x2a65u) {
			applied = tfa_write_reg_table(addr, tfa65_errata_0a, sizeof(tfa65_errata_0a) / sizeof(tfa65_errata_0a[0]));
		} else if (base_rev == 0x0c65u) {
			applied = tfa_write_reg_table(addr, tfa65_errata_0c, sizeof(tfa65_errata_0c) / sizeof(tfa65_errata_0c[0]));
		} else {
			applied = tfa_write_reg_table(addr, tfa65_errata_3c, sizeof(tfa65_errata_3c) / sizeof(tfa65_errata_3c[0]));
			if (applied && base_rev == 0x4c65u) {
				applied = amp_reg_write16(addr, 0x00u, 0x8041u) && amp_reg_write16(addr, 0x62u, 0x05c6u);
			}
		}
	} else {
		uint16_t f3 = 0;
		if ((ext_rev & 0xffu) == 0x66u && !tfa_get_bf(addr, TFA6X_BF_OTP_F3_11, &f3)) {
			return false;
		}
		if ((ext_rev & 0xffu) == 0x66u && f3 != 0) {
			uint16_t f4 = 0, f0 = 0;
			if (!tfa_get_bf(addr, TFA6X_BF_OTP_F4_15, &f4) || !tfa_get_bf(addr, TFA6X_BF_OTP_F0_9, &f0)) {
				return false;
			}
			ext_rev -= 1u;
			if (f0 == 0) {
				ext_rev |= 0x10000u;
			} else if (f4 == 0) {
				ext_rev |= 0x100000u;
			}
			if (f4 != 0) {
				ext_rev -= 1u;
			}
		}
		if ((ext_rev & 0xffu) == 0x66u) {
			uint16_t high = 0;
			if (!tfa_get_bf(addr, TFA6X_BF_REV_HI2, &high)) {
				return false;
			}
			ext_rev += (uint32_t)(high & 3u) * 0x100000u;
		}
		if ((ext_rev & 0xfffeu) == 0x3a64u) {
			ext_rev = 0x10000u | (ext_rev & 0xffffu);
		}
		if (!tfa_unlock_keys(addr)) {
			return false;
		}
		switch (ext_rev) {
		case 0x1a64u:
		case 0x11a64u:
			applied = tfa_write_reg_table(addr, tfa6x_errata_a, sizeof(tfa6x_errata_a) / sizeof(tfa6x_errata_a[0]));
			break;
		case 0x13a65u:
		case 0x103a65u:
			applied = tfa_write_reg_table(addr, tfa6x_errata_b, sizeof(tfa6x_errata_b) / sizeof(tfa6x_errata_b[0]));
			break;
		case 0x11a65u:
		case 0x101a65u:
			applied = tfa_write_reg_table(addr, tfa6x_errata_d, sizeof(tfa6x_errata_d) / sizeof(tfa6x_errata_d[0]));
			break;
		case 0x3a64u:
		case 0x13a64u:
			applied = tfa_write_reg_table(addr, tfa6x_errata_e, sizeof(tfa6x_errata_e) / sizeof(tfa6x_errata_e[0]));
			break;
		default:
			applied = tfa_write_reg_table(addr, tfa6x_errata_c, sizeof(tfa6x_errata_c) / sizeof(tfa6x_errata_c[0]));
			break;
		}
	}
	bool closed = amp_reg_write16(addr, TFA6X_REG_HIDDEN_KEY, 0x0000u);
	if (!applied || !closed || !tfa_set_bf(addr, TFA6X_BF_PWDN, 1) ||
	    !tfa_wait_manstate(addr, 0) || !tfa_set_bf(addr, TFA6X_BF_OPEN_PROTECT, 1)) {
		return false;
	}
	*revision = ext_rev;
	return true;
}

static bool
tfa986x_cold_startup_one(uint8_t addr, unsigned ch, uint32_t cal_mohm)
{
	tfa_ext_rev[ch & 1u] = 0;
	uint16_t rev_reg = 0, r6 = 0;
	if (!amp_reg_read16(addr, TFA6X_REG_REV, &rev_reg) ||
	    !amp_reg_read16(addr, TFA6X_REG_TYPE_BITS, &r6)) {
		return false;
	}

	uint16_t base_rev;
	if ((rev_reg & 0xffu) == 0x65u) {
		base_rev = (uint16_t)((r6 & 0xff00u) + 0x0a65u);
	} else {
		base_rev = (uint16_t)((((r6 & 0xf000u) | ((r6 >> 2) & 0x0300u) | (rev_reg & 0xffu)) + 0x0a00u) & 0xffffu);
	}

	uint16_t audfs = 0, cskip = 0;
	if (!tfa_get_bf(addr, TFA6X_BF_AUDFS, &audfs) || !tfa_get_bf(addr, TFA6X_BF_CSKIP_SAVE, &cskip)) {
		return false;
	}

	/* I2CR is auto-clearing; check it before the silicon-specific initialization. */
	uint16_t reset_control = 0;
	if (!amp_reg_write16(addr, TFA6X_REG_SYS_CONTROL0, 0x0002u) ||
	    !amp_reg_read16(addr, TFA6X_REG_SYS_CONTROL0, &reset_control) ||
	    (reset_control & 0x0002u) != 0 ||
	    !tfa_set_bf(addr, TFA6X_BF_INIT_DONE, 1)) {
		return false;
	}
	uint32_t ext_rev = 0;
	if (!tfa986x_apply_specific(addr, rev_reg, base_rev, &ext_rev)) {
		return false;
	}
	/* The device/profile tables leave audio_delay unchanged after silicon initialization. */
	uint16_t configured_audio = 0;
	if (!amp_reg_read16(addr, TFA6X_REG_AUDIO_CTRL, &configured_audio)) {
		return false;
	}

	if (!tfa_set_bf(addr, TFA6X_BF_AUDFS, audfs) || !tfa_set_bf(addr, TFA6X_BF_CSKIP_SAVE, cskip)) {
		return false;
	}

	/* Apply PLQ110 tfa98xx.cnt device bitfields + channel TDM slot routing */
	if (!tfa_write_bf_table(addr, tfa_cnt_dev_pre, sizeof(tfa_cnt_dev_pre) / sizeof(tfa_cnt_dev_pre[0]))) {
		return false;
	}
	if (ch == 0) {
		/* PLQ110 top receiver: sink slot 0. */
		if (!tfa_set_bf(addr, 0x2183u, 0) ||
		    !tfa_set_bf(addr, 0x2130u, 1) ||
		    !tfa_set_bf(addr, 0x21c3u, 1) ||
		    !tfa_set_bf(addr, 0x2203u, 0)) {
			return false;
		}
	} else {
		/* PLQ110 bottom speaker: sink slot 1. */
		if (!tfa_set_bf(addr, 0x2183u, 1) ||
		    !tfa_set_bf(addr, 0x2130u, 1) ||
		    !tfa_set_bf(addr, 0x21c3u, 0) ||
		    !tfa_set_bf(addr, 0x2203u, 1)) {
			return false;
		}
	}
	if (!tfa_write_bf_table(addr, tfa_cnt_dev_post, sizeof(tfa_cnt_dev_post) / sizeof(tfa_cnt_dev_post[0]))) {
		return false;
	}
	if (ch != 0 && !tfa_set_bf(addr, 0x7687u, 0xc0u)) {
		return false;
	}

	/* Apply 'stereo' profile init bitfields */
	if (!tfa_write_bf_table(addr, tfa_cnt_prof_stereo, sizeof(tfa_cnt_prof_stereo) / sizeof(tfa_cnt_prof_stereo[0]))) {
		return false;
	}
	uint16_t profile_audio = 0, profile_lnm = 0;
	if (!tfa_set_bf(addr, TFA6X_BF_SWPROFIL, 1) ||
	    !tfa_set_bf(addr, TFA6X_BF_SWVSTEP, 1) ||
	    !amp_reg_read16(addr, TFA6X_REG_AUDIO_CTRL, &profile_audio) ||
	    profile_audio != configured_audio ||
	    !amp_reg_read16(addr, 0x7cu, &profile_lnm) ||
	    ((profile_lnm >> 14) & 3u) != 1u) {
		return false;
	}
	tfa_ext_rev[ch & 1u] = ext_rev;

	say("TFA986x ch%u (%#x) cold init: rev=%#x r6=%#x ext_rev=%#x cal=%u mOhm\n",
	    ch, addr, rev_reg, r6, tfa_ext_rev[ch & 1u], cal_mohm);
	return true;
}

static bool
tfa986x_start_operating_one(uint8_t addr, unsigned ch, uint32_t cal_mohm)
{
	uint16_t swprof = 0;
	if (!amp_reg_read16(addr, TFA6X_REG_SWPROFIL, &swprof)) {
		return false;
	}
	if (tfa_ext_rev[ch & 1u] == 0 || swprof != 1u) {
		if (!tfa986x_cold_startup_one(addr, ch, cal_mohm)) {
			say("TFA986x ch%u (%#x) cold init failed\n", ch, addr);
			return false;
		}
	}
	if (!tfa_set_bf(addr, TFA6X_BF_PWDN, 0) ||
	    !tfa_set_bf(addr, TFA6X_BF_MANSCONF, 1) ||
	    !tfa_set_bf(addr, TFA6X_BF_AMPE, current_muted ? 0 : 1)) {
		return false;
	}
	if ((tfa_ext_rev[ch & 1u] & 0xfffeu) == 0x3a64u) {
		uint16_t f0 = 0;
		if (!amp_reg_read16(addr, TFA6X_REG_MTP0, &f0) ||
		    !amp_reg_write16(addr, TFA6X_REG_MTP0, (uint16_t)(f0 & ~(1u << 9)))) {
			return false;
		}
	}
	uint16_t r0 = 0, r1 = 0, r10 = 0, r11 = 0, r12 = 0, r51 = 0;
	bool ready = false;
	for (unsigned i = 0; i < 150; i++) {
		if (!amp_reg_read16(addr, TFA6X_REG_STATUS_FLAGS1, &r11) ||
		    !amp_reg_read16(addr, TFA6X_REG_SYS_STATUS0, &r12)) {
			return false;
		}
		if ((r11 & 1u) != 0 && (r11 & (1u << 2)) == 0 &&
		    (r12 & 0x0fu) >= (current_muted ? 6u : 9u) &&
		    (r12 & (1u << 13)) == 0) {
			ready = true;
			break;
		}
		delay_for_interval(1, NSEC_PER_MSEC);
	}
	if (!ready) {
		say("TFA986x ch%u (%#x) startup timed out: flg1=%#06x st0=%#06x\n", ch, addr, r11, r12);
		return false;
	}
	if (!amp_reg_read16(addr, TFA6X_REG_SYS_CONTROL0, &r0) ||
	    !amp_reg_read16(addr, TFA6X_REG_SYS_CONTROL1, &r1) ||
	    !amp_reg_read16(addr, TFA6X_REG_STATUS_FLAGS0, &r10) ||
	    !amp_reg_read16(addr, TFA6X_REG_AUDIO_CTRL, &r51)) {
		return false;
	}
	say("TFA986x ch%u (%#x) operating: r00=%#06x r01=%#06x flg0=%#06x flg1=%#06x st0=%#06x r51=%#06x\n",
	    ch, addr, r0, r1, r10, r11, r12, r51);
	return true;
}

static bool
tfa986x_powerdown_one(uint8_t addr)
{
	/* Attempt every cleanup operation even if an earlier transaction failed. */
	bool disabled = tfa_set_bf(addr, TFA6X_BF_AMPE, 0);
	delay_for_interval(1, NSEC_PER_MSEC);
	bool down = tfa_set_bf(addr, TFA6X_BF_PWDN, 1);
	bool stopped = tfa_wait_manstate(addr, 0);
	bool gated = stopped && tfa_set_bf(addr, TFA6X_BF_OPEN_PROTECT, 1);
	bool closed = amp_reg_write16(addr, TFA6X_REG_HIDDEN_KEY, 0x0000u);
	uint16_t control = 0;
	bool read = amp_reg_read16(addr, TFA6X_REG_SYS_CONTROL0, &control);
	return disabled && down && stopped && gated && closed && read && (control & 9u) == 1u;
}

static bool
tfa986x_powerdown_both(void)
{
	bool top = amp_bus_online && tfa986x_powerdown_one(addr_top);
	bool bottom = amp_bus_online && tfa986x_powerdown_one(addr_bot);
	power_state = top && bottom ? AMP_POWER_OFF : AMP_POWER_UNKNOWN;
	if (!top || !bottom) {
		say("smart amplifier powerdown failed (top=%d bottom=%d)\n", top, bottom);
	}
	return top && bottom;
}

bool
annibale_audio_amp_set_volume(uint32_t below_eighths_db, bool muted)
{
	if (power_state == AMP_POWER_ON && muted != current_muted) {
		if (!amp_bus_online || detected_amp != AMP_TYPE_TFA986X) return false;
		bool top = tfa_set_bf(addr_top, TFA6X_BF_AMPE, muted ? 0 : 1);
		bool bottom = tfa_set_bf(addr_bot, TFA6X_BF_AMPE, muted ? 0 : 1);
		if (!top || !bottom) {
			bool down = tfa986x_powerdown_both();
			say("smart amplifier mute transition failed (top=%d bottom=%d down=%d)\n", top, bottom, down);
			return false;
		}
	}
	current_below_eighths = below_eighths_db;
	current_muted = muted;
	return true;
}

bool
annibale_audio_amp_probe(void)
{
	gpio_init_once();
	if (!tlmm_base) return false;
	amp_ensure_ldo();
	if (!amp_ldo_voted) return false;

	/* Pulse hardware reset and detect deassert polarity on hub_i2c4 */
	gpio_push_pull(PIN_RST_TOP, false);
	gpio_push_pull(PIN_RST_BOT, false);
	delay_for_interval(2, NSEC_PER_MSEC);
	gpio_push_pull(PIN_RST_TOP, true);
	gpio_push_pull(PIN_RST_BOT, true);
	delay_for_interval(5, NSEC_PER_MSEC);
	tfa_rst_deassert_high = true;

	amp_bus_online = i2c_bus_recover_and_check();
	say("hub_i2c4 (SDA GPIO72=%u, SCL GPIO73=%u, ldob15=%d) bus_online=%d\n",
	    gpio_in(PIN_SDA), gpio_in(PIN_SCL), amp_ldo_voted, amp_bus_online);

	if (amp_bus_online) {
		if (!annibale_i2c_xfer(TFA_ADDR_TOP, NULL, 0, NULL, 0) &&
		    !annibale_i2c_xfer(TFA_ADDR_BOT, NULL, 0, NULL, 0)) {
			gpio_push_pull(PIN_RST_TOP, false);
			gpio_push_pull(PIN_RST_BOT, false);
			delay_for_interval(5, NSEC_PER_MSEC);
			tfa_rst_deassert_high = false;
		}

		uint16_t rev_top, rev_bot;
		if (amp_reg_read16(TFA_ADDR_TOP, TFA6X_REG_REV, &rev_top) &&
		    amp_reg_read16(TFA_ADDR_BOT, TFA6X_REG_REV, &rev_bot) &&
		    (rev_top & 0xffu) == (rev_bot & 0xffu) &&
		    ((rev_top & 0xffu) == 0x65u || (rev_top & 0xffu) == 0x66u)) {
			detected_amp = AMP_TYPE_TFA986X;
			annibale_guard_pcm_volume();
			addr_top = TFA_ADDR_TOP;
			addr_bot = TFA_ADDR_BOT;
			if (tfa986x_powerdown_both()) {
				say("PLQ110 TFA986x revisions %#x/%#x on I2C 0x34/0x35\n", rev_top, rev_bot);
				return true;
			}
		}
	}

	detected_amp = 0;
	say("PLQ110 speaker amplifiers unavailable\n");
	return false;
}

/* Verify both TFA manager transitions before changing the shared power state. */
bool
annibale_audio_amp_power(bool on)
{
	if (!tlmm_base || !detected_amp) return !on;
	if (power_state == (on ? AMP_POWER_ON : AMP_POWER_OFF)) {
		return true;
	}
	if (on) {
		amp_ensure_ldo();
		if (!amp_ldo_voted) {
			return false;
		}
		gpio_push_pull(PIN_RST_TOP, tfa_rst_deassert_high);
		gpio_push_pull(PIN_RST_BOT, tfa_rst_deassert_high);
		if (!amp_bus_online) {
			amp_bus_online = i2c_bus_recover_and_check();
		}
		if (!amp_bus_online) {
			return false;
		}
		if (detected_amp == AMP_TYPE_TFA986X) {
			if (power_state == AMP_POWER_UNKNOWN && !tfa986x_powerdown_both()) {
				return false;
			}
			bool top = tfa986x_start_operating_one(addr_top, 0, TFA_CAL_TOP_MOHM);
			bool bottom = top && tfa986x_start_operating_one(addr_bot, 1, TFA_CAL_BOT_MOHM);
			if (!top || !bottom) {
				bool down = tfa986x_powerdown_both();
				say("smart amplifier startup failed (top=%d bottom=%d down=%d)\n", top, bottom, down);
				return false;
			}
		} else {
			return false;
		}
		power_state = AMP_POWER_ON;
		say("smart amplifier powered on (top=%#x, bot=%#x, below=%u.%03u dB, muted=%d)\n",
		    addr_top, addr_bot, current_below_eighths / 8, (current_below_eighths % 8) * 125, current_muted);
	} else {
		if (detected_amp == AMP_TYPE_TFA986X) {
			bool down = tfa986x_powerdown_both();
			if (!down) {
				return false;
			}
		} else {
			return false;
		}
		say("smart amplifier powered off\n");
	}
	return true;
}

void
annibale_audio_amp_status(const char *when)
{
	gpio_init_once();
	say("status (%s): type=%d power_state=%d bus_online=%d top=%#x(%u mOhm) bot=%#x(%u mOhm)\n",
	    when, detected_amp, power_state, amp_bus_online,
	    addr_top, TFA_CAL_TOP_MOHM, addr_bot, TFA_CAL_BOT_MOHM);
}

void
annibale_audio_amp_release(void)
{
	if (!tlmm_base) return;
	if (!annibale_audio_amp_power(false) && detected_amp) {
		gpio_push_pull(PIN_RST_TOP, !tfa_rst_deassert_high);
		gpio_push_pull(PIN_RST_BOT, !tfa_rst_deassert_high);
		delay_for_interval(2, NSEC_PER_MSEC);
	}
	for (unsigned i = 0; i < sizeof(amp_pins) / sizeof(amp_pins[0]); i++) {
		tlmm_wr(GPIO_IO(amp_pins[i]), amp_pin_out[i]);
		tlmm_wr(GPIO_CFG(amp_pins[i]), amp_pin_cfg[i]);
	}
	ml_io_unmap(tlmm_base, TLMM_SIZE);
	tlmm_base = 0;
}
