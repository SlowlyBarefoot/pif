// SPDX-License-Identifier: BSD-3-Clause
// A PMW3901 in memory behind a PifSpiPort: a register space of 128 bytes, the product and revision IDs the
// setup checks, and a motion burst the test fills in.
//
// The chip is driven as a device of SDT_BUS, so the emulator is told nothing but chip selects and bytes and
// has to make the conversation out of them itself: the first byte after the chip select goes low is the
// address, its bit 7 says which way the rest of them go, and everything after it is data. That is the point
// of driving it this way, so the test watches it happen rather than taking it on trust.
//
// Reading the motion burst empties the movement, as the device does, so a reading that is taken twice gives
// the movement once and nothing the second time.
//
// The register space is flat, and the real device's is not: 0x7F switches between banks of it, and PixArt
// says nothing about which. So the setup list writes the same address more than once meaning different
// registers, and what it leaves behind at an address says little. Every write is logged instead, in order,
// which is how a test asks what the setup did rather than what it ended with.
#ifndef PMW3901_EMU_H
#define PMW3901_EMU_H

#include "sensor/flow/pif_pmw3901.h"

#include <string.h>


#define PMW3901_EMU_REG_SIZE	0x80	// Registers are 7 bit: bit 7 of the byte on the wire is not address
#define PMW3901_EMU_LOG_SIZE	256		// Writes kept, which is more than the setup makes


typedef struct
{
	uint8_t reg[PMW3901_EMU_REG_SIZE];	// The register space, as the device would read and write it
	uint8_t burst[PMW3901_MOTION_BURST_SIZE];	// What a motion burst gives back

	// Every write, in the order it was made. Writes past the end of it are counted and not kept.
	uint8_t log_reg[PMW3901_EMU_LOG_SIZE];
	uint8_t log_value[PMW3901_EMU_LOG_SIZE];
	int log_count;

	BOOL selected;			// Chip select is low
	int phase;				// Bytes moved since it went low
	uint8_t addr;			// Address of the conversation under way
	BOOL writing;			// Bit 7 of it was set

	int writes;				// Register writes taken
	int reads;				// Register reads taken, motion bursts among them
	int bursts;				// Motion bursts read
	int resets;				// Writes of 0x5A into PMW3901_REG_POWER_UP_RESET
	int selects;			// Times the chip select went low
	uint8_t last_write_reg;	// Register the last write went to
	uint8_t last_write_value;

	int fail_in;			// Transfers that go through before they all fail, -1 for never
	int transfers;			// Transfers the device was asked for, failed ones among them
} Pmw3901Emu;


// Puts one reading into the motion burst. The device would see this; a test says what it saw.
static void pmw3901Emu_SetMotion(Pmw3901Emu* p_emu, BOOL motion, int16_t delta_x, int16_t delta_y,
		uint8_t squal, uint8_t shutter_upper)
{
	memset(p_emu->burst, 0, sizeof(p_emu->burst));
	p_emu->burst[0] = motion ? 0x80 : 0x00;
	p_emu->burst[1] = 0x1F;								// observation, whatever the device makes of itself
	p_emu->burst[2] = (uint8_t)((uint16_t)delta_x & 0xFF);
	p_emu->burst[3] = (uint8_t)((uint16_t)delta_x >> 8);
	p_emu->burst[4] = (uint8_t)((uint16_t)delta_y & 0xFF);
	p_emu->burst[5] = (uint8_t)((uint16_t)delta_y >> 8);
	p_emu->burst[6] = squal;
	p_emu->burst[7] = 0x40;								// raw sum
	p_emu->burst[8] = 0x80;								// raw max
	p_emu->burst[9] = 0x10;								// raw min
	p_emu->burst[10] = shutter_upper;
	p_emu->burst[11] = 0x5E;							// shutter, low byte
}

static void pmw3901Emu_Reset(Pmw3901Emu* p_emu)
{
	memset(p_emu, 0, sizeof(Pmw3901Emu));
	p_emu->reg[PMW3901_REG_PRODUCT_ID] = PMW3901_PRODUCT_ID;
	p_emu->reg[PMW3901_REG_REVISION_ID] = 0x01;
	p_emu->fail_in = -1;
}

// Where the write at or after `from` that went to reg is in the log, or -1 when there is no such write.
static int pmw3901Emu_FindWrite(const Pmw3901Emu* p_emu, int from, uint8_t reg)
{
	int i;
	int count = p_emu->log_count < PMW3901_EMU_LOG_SIZE ? p_emu->log_count : PMW3901_EMU_LOG_SIZE;

	for (i = from < 0 ? 0 : from; i < count; i++) {
		if (p_emu->log_reg[i] == reg) return i;
	}
	return -1;
}

// The chip select of the device, from the act_select of the port.
static void pmw3901Emu_Select(Pmw3901Emu* p_emu, BOOL select)
{
	if (select && !p_emu->selected) {
		p_emu->phase = 0;
		p_emu->selects++;
	}
	p_emu->selected = select;
}

// Bytes of the port, from its act_transfer. The chip select has to be low for any of it to mean anything.
static BOOL pmw3901Emu_Transfer(Pmw3901Emu* p_emu, const uint8_t* p_write, uint8_t* p_read, size_t size)
{
	size_t i;

	p_emu->transfers++;
	if (p_emu->fail_in >= 0) {
		if (!p_emu->fail_in) return FALSE;
		p_emu->fail_in--;
	}
	if (!p_emu->selected) return FALSE;

	for (i = 0; i < size; i++) {
		uint8_t out = 0;

		if (!p_emu->phase) {
			uint8_t byte = p_write ? p_write[i] : 0xFF;

			p_emu->writing = (byte & PMW3901_WRITE_BIT) ? TRUE : FALSE;
			p_emu->addr = (uint8_t)(byte & (PMW3901_EMU_REG_SIZE - 1));
			if (!p_emu->writing) p_emu->reads++;
		}
		else if (p_emu->writing) {
			uint8_t byte = p_write ? p_write[i] : 0xFF;

			p_emu->reg[p_emu->addr] = byte;
			p_emu->last_write_reg = p_emu->addr;
			p_emu->last_write_value = byte;
			if (p_emu->log_count < PMW3901_EMU_LOG_SIZE) {
				p_emu->log_reg[p_emu->log_count] = p_emu->addr;
				p_emu->log_value[p_emu->log_count] = byte;
			}
			p_emu->log_count++;
			p_emu->writes++;
			if (p_emu->addr == PMW3901_REG_POWER_UP_RESET && byte == 0x5A) p_emu->resets++;
		}
		else if (p_emu->addr == PMW3901_REG_MOTION_BURST) {
			int index = p_emu->phase - 1;

			out = index < PMW3901_MOTION_BURST_SIZE ? p_emu->burst[index] : 0;
			// The last byte of the burst is where the device lets go of the movement it had.
			if (index == PMW3901_MOTION_BURST_SIZE - 1) {
				p_emu->bursts++;
				memset(p_emu->burst, 0, sizeof(p_emu->burst));
			}
		}
		else {
			out = p_emu->reg[p_emu->addr];
		}

		if (p_read) p_read[i] = out;
		p_emu->phase++;
	}
	return TRUE;
}

#endif	// PMW3901_EMU_H
