// SPDX-License-Identifier: BSD-3-Clause
// A VL53L1X in memory behind a PifI2cPort: a flat register space at 16 bit addresses, the model ID and the
// firmware status the setup reads, the mode start and interrupt clear registers that drive the measurements,
// and a result block the test fills in.
//
// A measurement becomes ready after polls_to_ready reads of the GPIO1 status, so a test can have one waiting
// at once, which is what the setup needs, or make the driver poll for it.
#ifndef VL53L1X_EMU_H
#define VL53L1X_EMU_H

#include "sensor/range/pif_vl53l1x.h"

#include <string.h>


#define VL53L1X_EMU_REG_SIZE	0x0140	// Up to VL53L1X_REG_ROI_CONFIG_MODE_ROI_CENTRE_SPAD

#define VL53L1X_EMU_CLOCK_PLL	1000	// PLL clocks in a millisecond, as VL53L1X_REG_RESULT_OSC_CALIBRATE_VAL
#define VL53L1X_EMU_OPTICAL_CENTRE	0xAF	// SPAD the optical centre of the part is at


typedef struct
{
	uint8_t reg[VL53L1X_EMU_REG_SIZE];	// The register space, as the device would read and write it
	uint8_t addr;			// Address the device answers at
	BOOL ranging;			// Set by a start, cleared by a stop
	BOOL data_ready;		// Whether a measurement is waiting to be read
	int polls_to_ready;		// GPIO1 status reads a started measurement takes before it is ready
	int pending;			// Of those, the ones still to come
	int starts, stops, clears;	// Commands taken
	int config_writes;		// Registers of the configuration block the setup has walked through
	int result_reads;		// Reads of the result block
	int fail_in;			// Transfers that go through before they all fail, -1 for never
	int transfers;			// Transfers the device was asked for, failed ones among them
} Vl53l1xEmu;


// Puts one measurement into the result registers. The device would do this itself; a test says what it came to.
static void vl53l1xEmu_SetResult(Vl53l1xEmu* p_emu, uint8_t status, uint16_t distance, uint16_t signal,
		uint16_t ambient, uint8_t spads)
{
	uint8_t* p_result = p_emu->reg + VL53L1X_REG_RESULT_RANGE_STATUS;

	memset(p_result, 0, VL53L1X_RESULT_SIZE);
	p_result[0] = status;
	p_result[3] = spads;
	p_result[7] = (uint8_t)(ambient >> 8);
	p_result[8] = (uint8_t)ambient;
	p_result[13] = (uint8_t)(distance >> 8);
	p_result[14] = (uint8_t)distance;
	p_result[15] = (uint8_t)(signal >> 8);
	p_result[16] = (uint8_t)signal;
}

static void vl53l1xEmu_Reset(Vl53l1xEmu* p_emu)
{
	memset(p_emu, 0, sizeof(Vl53l1xEmu));
	p_emu->addr = VL53L1X_I2C_ADDR;
	p_emu->fail_in = -1;

	// A booted firmware, which is what the setup waits for.
	p_emu->reg[VL53L1X_REG_FIRMWARE_SYSTEM_STATUS] = 0x01;
	p_emu->reg[VL53L1X_REG_IDENTIFICATION_MODEL_ID] = (uint8_t)(VL53L1X_MODEL_ID >> 8);
	p_emu->reg[VL53L1X_REG_IDENTIFICATION_MODEL_ID + 1] = (uint8_t)VL53L1X_MODEL_ID;
	p_emu->reg[VL53L1X_REG_RESULT_OSC_CALIBRATE_VAL] = (uint8_t)(VL53L1X_EMU_CLOCK_PLL >> 8);
	p_emu->reg[VL53L1X_REG_RESULT_OSC_CALIBRATE_VAL + 1] = (uint8_t)VL53L1X_EMU_CLOCK_PLL;
	p_emu->reg[VL53L1X_REG_ROI_CONFIG_MODE_ROI_CENTRE_SPAD] = VL53L1X_EMU_OPTICAL_CENTRE;

	vl53l1xEmu_SetResult(p_emu, 9, 0, 0, 0, 0);
}

// TRUE while the device still answers. fail_in counts the transfers that go through first.
static BOOL vl53l1xEmu_Alive(Vl53l1xEmu* p_emu)
{
	p_emu->transfers++;
	if (p_emu->fail_in < 0) return TRUE;
	if (p_emu->fail_in > 0) {
		p_emu->fail_in--;
		return TRUE;
	}
	return FALSE;
}

// The level GPIO1 goes to when a measurement is ready, which bit 4 of the mux control turns around.
static uint8_t vl53l1xEmu_Polarity(Vl53l1xEmu* p_emu)
{
	return (p_emu->reg[VL53L1X_REG_GPIO_HV_MUX_CTRL] & 0x10) ? 0 : 1;
}

// Brings a started measurement one poll nearer to being ready and puts the answer on the GPIO1 status.
static void vl53l1xEmu_Poll(Vl53l1xEmu* p_emu)
{
	uint8_t level;

	if (p_emu->ranging && !p_emu->data_ready) {
		if (p_emu->pending > 0) p_emu->pending--;
		else p_emu->data_ready = TRUE;
	}

	level = p_emu->data_ready ? vl53l1xEmu_Polarity(p_emu) : (uint8_t)(1 - vl53l1xEmu_Polarity(p_emu));
	p_emu->reg[VL53L1X_REG_GPIO_TIO_HV_STATUS] = level;
}

static PifI2cReturn vl53l1xEmu_Read(Vl53l1xEmu* p_emu, uint32_t iaddr, uint8_t isize, uint8_t* p_data, size_t size)
{
	size_t i;

	if (!vl53l1xEmu_Alive(p_emu)) return IR_ERROR;
	// Every register of this device is at a 16 bit address.
	if (isize != 2) return IR_ERROR;
	if (iaddr + size > VL53L1X_EMU_REG_SIZE) return IR_ERROR;

	if (iaddr == VL53L1X_REG_GPIO_TIO_HV_STATUS) vl53l1xEmu_Poll(p_emu);
	if (iaddr == VL53L1X_REG_RESULT_RANGE_STATUS) p_emu->result_reads++;

	for (i = 0; i < size; i++) p_data[i] = p_emu->reg[iaddr + i];
	return IR_COMPLETE;
}

// TRUE when a write of size bytes from iaddr covers the register at reg.
static BOOL vl53l1xEmu_Covers(uint32_t iaddr, size_t size, uint16_t reg)
{
	return iaddr <= reg && iaddr + size > reg;
}

static PifI2cReturn vl53l1xEmu_Write(Vl53l1xEmu* p_emu, uint32_t iaddr, uint8_t isize, uint8_t* p_data, size_t size)
{
	size_t i;

	if (!vl53l1xEmu_Alive(p_emu)) return IR_ERROR;
	if (isize != 2) return IR_ERROR;
	if (iaddr + size > VL53L1X_EMU_REG_SIZE) return IR_ERROR;

	for (i = 0; i < size; i++) p_emu->reg[iaddr + i] = p_data[i];

	// The setup walks the configuration block one register at a time from the first of them. Counting the
	// writes that carry that walk on tells it from every other write into the block, which the settings
	// make later and out of that order.
	if (size == 1 && iaddr <= VL53L1X_REG_SYSTEM_MODE_START &&
			iaddr == (uint32_t)VL53L1X_REG_CONFIG_FIRST + p_emu->config_writes) p_emu->config_writes++;

	if (vl53l1xEmu_Covers(iaddr, size, VL53L1X_REG_SYSTEM_MODE_START)) {
		uint8_t mode = p_emu->reg[VL53L1X_REG_SYSTEM_MODE_START];

		// The abort bit is what drops a measurement under way and takes the device out of the mode it is
		// in. Clearing the mode bits on their own does not reach a device that is already measuring: it
		// carries on to the end of that measurement and, in the timed mode, straight into the next one.
		// A driver that stops with 0x00 alone leaves it ranging, which is what this models.
		if (mode & VL53L1X_MODE_START_ABORT) {
			p_emu->ranging = FALSE;
			p_emu->data_ready = FALSE;
			p_emu->stops++;
		}
		else if (mode == VL53L1X_MODE_START_RANGING) {
			p_emu->ranging = TRUE;
			p_emu->pending = p_emu->polls_to_ready;
			p_emu->starts++;
		}
	}
	if (vl53l1xEmu_Covers(iaddr, size, VL53L1X_REG_SYSTEM_INTERRUPT_CLEAR) &&
			p_emu->reg[VL53L1X_REG_SYSTEM_INTERRUPT_CLEAR]) {
		// The measurement is let go of and the device starts filling the registers for the next one.
		p_emu->data_ready = FALSE;
		p_emu->pending = p_emu->polls_to_ready;
		p_emu->clears++;
	}
	if (vl53l1xEmu_Covers(iaddr, size, VL53L1X_REG_I2C_SLAVE_DEVICE_ADDRESS)) {
		p_emu->addr = p_emu->reg[VL53L1X_REG_I2C_SLAVE_DEVICE_ADDRESS] & 0x7F;
	}
	return IR_COMPLETE;
}


#endif  // VL53L1X_EMU_H
