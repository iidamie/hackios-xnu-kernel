#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../../xnu26/files/bsd/dev/board/Ace6TorchHardware.h"

static uint8_t registers[256], initial[256];
static unsigned writes, fail_at;
static int corrupt_read = -1;

static bool
read_reg(uint8_t reg, uint8_t *value)
{
	if (reg == corrupt_read) {
		return false;
	}
	*value = registers[reg];
	return true;
}

static bool
write_reg(uint8_t reg, uint8_t value)
{
	assert(reg == TORCH_MODULE || reg == TORCH_CHANNELS || reg == TORCH_RESOLUTION ||
	    reg == TORCH_TIMER || reg == TORCH_TIMER + 3 || reg == TORCH_CURRENT || reg == TORCH_CURRENT + 3);
	registers[reg] = value;
	return ++writes != fail_at;
}

int
main(void)
{
	const struct torch_io io = { read_reg, write_reg };
	struct torch_hardware hardware = { 0 };
	initial[TORCH_MODULE] = 0x10;
	initial[TORCH_CHANNELS] = 0xa0;
	initial[TORCH_CURRENT] = 0x81;
	initial[TORCH_CURRENT + 3] = 0x82;
	initial[TORCH_TIMER] = 0xf0;
	initial[TORCH_TIMER + 3] = 0xe0;
	initial[TORCH_RESOLUTION] = 0x0f;
	memcpy(registers, initial, sizeof(registers));

	for (uint32_t level = 1; level <= TORCH_MAX_LEVEL; level++) {
		assert(torch_current_code(level) <= 7);
		assert(torch_current_code(level) >= torch_current_code(level - 1));
	}
	assert(torch_current_code(250) == 1 && torch_current_code(500) == 3);
	assert(torch_current_code(750) == 5 && torch_current_code(1000) == 7);
	assert(torch_hardware_on(&io, &hardware, torch_current_code(1000)));
	unsigned on_writes = writes;
	assert(registers[TORCH_CHANNELS] == 0xa9 && registers[TORCH_MODULE] == 0x90);
	assert(registers[TORCH_RESOLUTION] == 0x06);
	assert(registers[TORCH_CURRENT] == 0x87 && registers[TORCH_CURRENT + 3] == 0x87);
	assert(torch_set_current(&io, 1));
	assert(registers[TORCH_CHANNELS] == 0xa9 && registers[TORCH_MODULE] == 0x90);
	assert(registers[TORCH_CURRENT] == 0x81 && registers[TORCH_CURRENT + 3] == 0x81);
	assert(torch_hardware_off(&io, &hardware));
	assert(memcmp(registers, initial, sizeof(registers)) == 0);

	for (unsigned write_index = 1; write_index <= on_writes; write_index++) {
		writes = 0;
		fail_at = write_index;
		assert(!torch_hardware_on(&io, &hardware, 4));
		assert(hardware.claimed);
		assert(torch_hardware_off(&io, &hardware));
		assert(memcmp(registers, initial, sizeof(registers)) == 0);
	}
	fail_at = 0;
	assert(torch_hardware_on(&io, &hardware, 4));
	corrupt_read = TORCH_CHANNELS;
	assert(!torch_hardware_off(&io, &hardware));
	assert(hardware.claimed && (registers[TORCH_MODULE] & TORCH_MODULE_ON) == 0);
	corrupt_read = -1;
	assert(torch_hardware_off(&io, &hardware));
	assert(memcmp(registers, initial, sizeof(registers)) == 0);

	writes = 0;
	registers[TORCH_STROBE + 3] = 0x04;
	assert(!torch_hardware_on(&io, &hardware, 4) && !hardware.claimed && writes == 0);
	registers[TORCH_STROBE + 3] = 0;
	registers[TORCH_CHANNELS] |= 0x02;
	assert(!torch_hardware_on(&io, &hardware, 4) && !hardware.claimed && writes == 0);
	registers[TORCH_CHANNELS] = initial[TORCH_CHANNELS];
	registers[TORCH_STATUS2] = 0x20;
	assert(!torch_hardware_on(&io, &hardware, 4) && !hardware.claimed && writes == 0);
	puts("Torch levels, dual-channel current and rollback passed");
}
