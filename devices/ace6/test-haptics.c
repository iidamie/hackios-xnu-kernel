/* Host regression for the production PMIH010X command and PCM paths. */
#include <assert.h>
#include <string.h>

#include "../../xnu26/files/bsd/dev/board/Ace6HapticsHardware.h"
#include "../../xnu26/files/bsd/dev/board/Ace6HapticsStream.h"

static uint8_t registers[HAP_BLOCKS][256], initial[HAP_BLOCKS][256];
static unsigned transfers, fail_at, enabled_after, elapsed;
static bool stall_brake, deny_disable;

static bool
read_register(unsigned block, uint8_t reg, uint8_t *data, unsigned size)
{
	if (++transfers == fail_at) {
		return false;
	}
	memcpy(data, &registers[block][reg], size);
	return true;
}

static bool
write_register(unsigned block, uint8_t reg, const uint8_t *data, unsigned size)
{
	bool acknowledged = ++transfers != fail_at;
	assert(block != HAP_BOOST);
	if (block == HAP_CFG && reg == HAP_ENABLE) {
		if ((data[0] & HAP_ENABLED) != 0) {
			enabled_after = elapsed;
		} else if (deny_disable) {
			return false;
		} else {
			registers[HAP_CFG][HAP_HPWR] = HAP_OFF;
		}
	}
	if (block == HAP_CFG && reg == HAP_PLAY) {
		if ((data[0] & HAP_PLAYING) != 0) {
			assert(enabled_after >= HAP_DEBOUNCE_US);
			assert(registers[HAP_CFG][HAP_VMAX] == 25);
			assert(registers[HAP_CFG][HAP_TRIGGER] & HAP_IGNORE_SWR);
			assert(data[0] & HAP_BRAKE);
			registers[HAP_CFG][HAP_HPWR] = HAP_READY;
		} else if (!stall_brake) {
			registers[HAP_CFG][HAP_HPWR] = HAP_OFF;
		}
	}
	if (block == HAP_CFG && reg == HAP_CLEAR) {
		registers[HAP_CFG][HAP_FAULT] &= ~data[0];
	} else {
		/* Lost acknowledgements also model writes that already changed the peripheral. */
		memcpy(&registers[block][reg], data, size);
	}
	return acknowledged;
}

static void delay(unsigned us) { elapsed += us; }
static const struct hap_io io = { read_register, write_register, delay };

static void
reset(void)
{
	memset(&registers, 0, sizeof(registers));
	registers[HAP_CFG][HAP_REV + 1] = registers[HAP_PTN][HAP_REV + 1] = HAP_MAJOR;
	registers[HAP_CFG][HAP_HW_CONFIG] = HAP_HV;
	registers[HAP_CFG][HAP_AUTORES] = 0x82;
	registers[HAP_CFG][HAP_TRIGGER] = 0x01;
	registers[HAP_CFG][HAP_VMAX] = 31;
	registers[HAP_PTN][HAP_CL_VDRIVE] = 0x81;
	memcpy(initial, registers, sizeof(initial));
	transfers = fail_at = enabled_after = elapsed = 0;
	stall_brake = deny_disable = false;
}

static void
hardware_test(void)
{
	struct hap_motor motor = { 0 };
	uint8_t revisions[HAP_BLOCKS][2], fault;
	bool clean = true;
	assert(hap_apid_count_valid(896) && hap_apid_count_valid(1024));
	assert(!hap_apid_count_valid(0) && !hap_apid_count_valid(1025));
	reset();
	assert(hap_probe(&io, revisions));
	registers[HAP_PTN][HAP_REV + 1] = 4;
	assert(!hap_probe(&io, revisions));
	registers[HAP_PTN][HAP_REV + 1] = 5;
	registers[HAP_CFG][HAP_HW_CONFIG] = 0;
	assert(!hap_probe(&io, revisions));
	reset();
	registers[HAP_BOOST][HAP_BOOST_ENABLE] = HAP_ENABLED;
	assert(!hap_start(&io, &motor, 160, &fault));
	assert(motor.touched == 0 && !motor.owns_play);
	reset();
	assert(hap_start(&io, &motor, 160, &fault));
	unsigned start_transfers = transfers;
	assert(hap_stop(&io, &motor, &clean) && clean);
	assert(memcmp(initial, registers, sizeof(registers)) == 0);
	unsigned stop_transfers = transfers;
	for (unsigned at = 1; at <= stop_transfers; at++) {
		reset();
		clean = true;
		fail_at = at;
		assert(hap_start(&io, &motor, 160, &fault) == (at > start_transfers));
		if (!hap_stop(&io, &motor, &clean)) {
			assert(hap_stop(&io, &motor, &clean));
		}
		assert(memcmp(initial, registers, sizeof(registers)) == 0);
	}
	reset();
	clean = true;
	assert(hap_start(&io, &motor, 160, &fault));
	stall_brake = true;
	deny_disable = true;
	assert(!hap_stop(&io, &motor, &clean));
	assert(!clean && motor.owns_play && motor.touched != 0);
	deny_disable = false;
	assert(hap_stop(&io, &motor, &clean) && !clean);
	assert(memcmp(initial, registers, sizeof(registers)) == 0);
}

static void
stream_test(void)
{
	struct hap_stream stream = { 0 };
	int16_t half[] = { -32768, 32767 };
	int16_t silent[284] = { 0 };
	uint8_t amp;
	hap_stream_push(&stream, half, 1);
	hap_stream_push(&stream, half + 1, 1);
	assert(!hap_stream_take(&stream, &amp));
	hap_stream_end(&stream);
	assert(hap_stream_take(&stream, &amp) && amp == 255);
	hap_stream_push(&stream, silent, 284);
	assert(!hap_stream_take(&stream, &amp));
	hap_stream_push(&stream, half, 2);
	hap_stream_push(&stream, silent, 284);
	hap_stream_push(&stream, silent, 284);
	assert(hap_stream_take(&stream, &amp) && amp > 0);
	assert(hap_stream_take(&stream, &amp) && amp == 0);
	assert(!hap_stream_take(&stream, &amp));
	for (unsigned i = 0; i < HAP_RING * 3; i++) {
		hap_stream_push(&stream, half, 2);
		hap_stream_end(&stream);
	}
	assert(stream.head - stream.tail == HAP_RING);
}

int main(void)
{
	hardware_test();
	stream_test();
	return 0;
}
