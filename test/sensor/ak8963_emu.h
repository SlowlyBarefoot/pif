// SPDX-License-Identifier: BSD-3-Clause
// An AK8963 in memory: the device ID register, the fuse ROM that only answers in the mode of its own, the
// measurement that waits in the six output registers with the ready bit over it and the ST2 behind it, the
// coil of the self test, and the soft reset.
//
// A read is answered register by register, so the same device serves a driver that reads a run of them in
// one transfer on I2C or SPI and one that reaches it through the auxiliary master of an MPU, which carries
// one register at a time.
//
// Three things the datasheet says about the device are modelled on purpose, because the driver has to deal
// with all of them: no mode may be entered from another one without power down in between, which the device
// here records rather than refuses; a single measurement and a self test leave the device in power down; and
// the fuse ROM is only readable in the fuse ROM access mode.
#ifndef AK8963_EMU_H
#define AK8963_EMU_H

#include "sensor/mag/pif_ak8963_i2c.h"

#include <string.h>


typedef struct
{
	uint8_t wia, info;					// What the identification registers read
	uint8_t cntl1, astc;				// The registers that can be written and read back
	uint8_t asa[AXIS_COUNT];			// The fuse ROM of the device
	int16_t field[AXIS_COUNT];			// What a measurement of the field comes to
	int16_t self_test[AXIS_COUNT];		// What one with the coil of the self test on comes to
	int16_t data[AXIS_COUNT];			// The measurement in the output registers
	BOOL ready;							// The ready bit over it
	BOOL overflow;						// HOFL with it, the field being past the range of the device
	BOOL bad_mode_change;				// A mode was entered from another one without power down in between
	int not_ready_reads;				// Status reads a measurement takes before it is ready
	int pending_reads;					// What is left of them
	uint16_t ms_per_status_read;		// Milliseconds a status read takes, for a device that is late
	int measurements;					// Measurements the device has made
	int resets;							// Soft resets it was given
	int fail_in;						// Transfers that go through before they all fail, -1 for never
	int transfers;						// Transfers the device was asked for, failed ones among them
} Ak8963Emu;


static void ak8963Emu_Reset(Ak8963Emu *p_emu)
{
	int axis;

	memset(p_emu, 0, sizeof(Ak8963Emu));
	p_emu->wia = AK8963_WIA_CONST;
	// What the device holds after power on: power down, 14 bit, the coil off.
	p_emu->cntl1 = AK8963_MODE_POWER_DOWN | AK8963_BIT_14;
	// A deviation of 1.125, 1 and 0.75, which the driver works out of these.
	p_emu->asa[AXIS_X] = 160;
	p_emu->asa[AXIS_Y] = 128;
	p_emu->asa[AXIS_Z] = 64;
	for (axis = 0; axis < AXIS_COUNT; axis++) {
		p_emu->field[axis] = (int16_t)(1000 * (axis + 1));
	}
	// The field of the coil, within the limits the datasheet gives for 16 bit.
	p_emu->self_test[AXIS_X] = 100;
	p_emu->self_test[AXIS_Y] = -100;
	p_emu->self_test[AXIS_Z] = -2000;
	p_emu->fail_in = -1;
}

// Makes one measurement out of whatever the mode asks for, and leaves it in the output registers.
static void ak8963Emu_Measure(Ak8963Emu *p_emu)
{
	const int16_t *p_source;
	int axis;

	if ((p_emu->cntl1 & AK8963_MODE_MASK) == AK8963_MODE_SELF_TEST) {
		// Without the coil the self test measures nothing, which is a device that fails it.
		p_source = (p_emu->astc & AK8963_SELF_MASK) ? p_emu->self_test : p_emu->field;
	}
	else {
		p_source = p_emu->field;
	}
	for (axis = 0; axis < AXIS_COUNT; axis++) p_emu->data[axis] = p_source[axis];

	p_emu->measurements++;
	p_emu->pending_reads = p_emu->not_ready_reads;
	p_emu->ready = p_emu->pending_reads <= 0;

	// One measurement is all these two modes make, and the device powers down behind them.
	switch (p_emu->cntl1 & AK8963_MODE_MASK) {
	case AK8963_MODE_SINGLE:
	case AK8963_MODE_SELF_TEST:
		p_emu->cntl1 = (uint8_t)((p_emu->cntl1 & ~AK8963_MODE_MASK) | AK8963_MODE_POWER_DOWN);
		break;

	default:
		break;
	}
}

static BOOL ak8963Emu_Alive(Ak8963Emu *p_emu)
{
	p_emu->transfers++;
	if (p_emu->fail_in < 0) return TRUE;
	if (p_emu->fail_in > 0) {
		p_emu->fail_in--;
		return TRUE;
	}
	return FALSE;
}

// One register of the device, with what reading it does to the device. FALSE for a register that does not
// answer, which is what the fuse ROM does outside its own mode.
static BOOL ak8963Emu_ReadReg(Ak8963Emu *p_emu, uint8_t reg, uint8_t *p_data)
{
	switch (reg) {
	case AK8963_REG_WIA:
		*p_data = p_emu->wia;
		return TRUE;

	case AK8963_REG_INFO:
		*p_data = p_emu->info;
		return TRUE;

	case AK8963_REG_ST1:
		pif_cumulative_timer1ms += p_emu->ms_per_status_read;
		*p_data = p_emu->ready ? AK8963_DRDY_MASK : 0;
		// A measurement that is still running answers "not ready" for so many reads of the status.
		if (p_emu->pending_reads > 0) {
			p_emu->pending_reads--;
			p_emu->ready = p_emu->pending_reads <= 0;
		}
		return TRUE;

	// The six output registers, each axis LSB first, in the order X, Y, Z.
	case AK8963_REG_HXL:	*p_data = (uint8_t)p_emu->data[AXIS_X]; return TRUE;
	case AK8963_REG_HXH:	*p_data = (uint8_t)(p_emu->data[AXIS_X] >> 8); return TRUE;
	case AK8963_REG_HYL:	*p_data = (uint8_t)p_emu->data[AXIS_Y]; return TRUE;
	case AK8963_REG_HYH:	*p_data = (uint8_t)(p_emu->data[AXIS_Y] >> 8); return TRUE;
	case AK8963_REG_HZL:	*p_data = (uint8_t)p_emu->data[AXIS_Z]; return TRUE;
	case AK8963_REG_HZH:	*p_data = (uint8_t)(p_emu->data[AXIS_Z] >> 8); return TRUE;

	case AK8963_REG_ST2:
		*p_data = (uint8_t)((p_emu->overflow ? AK8963_HOFL_MASK : 0) | (p_emu->cntl1 & AK8963_BIT_MASK));
		// Reading ST2 is what lets the device measure again, and in a continuous mode the next
		// measurement follows at once.
		p_emu->ready = FALSE;
		switch (p_emu->cntl1 & AK8963_MODE_MASK) {
		case AK8963_MODE_CONTINUOUS_1:
		case AK8963_MODE_CONTINUOUS_2:
			ak8963Emu_Measure(p_emu);
			break;

		default:
			break;
		}
		return TRUE;

	case AK8963_REG_CNTL1:
		*p_data = p_emu->cntl1;
		return TRUE;

	case AK8963_REG_ASTC:
		*p_data = p_emu->astc;
		return TRUE;

	// The fuse ROM answers in the mode of its own and nowhere else.
	case AK8963_REG_ASAX:
	case AK8963_REG_ASAY:
	case AK8963_REG_ASAZ:
		if ((p_emu->cntl1 & AK8963_MODE_MASK) != AK8963_MODE_FUSE_ROM) return FALSE;
		*p_data = p_emu->asa[reg - AK8963_REG_ASAX];
		return TRUE;

	default:
		return FALSE;
	}
}

static PifI2cReturn ak8963Emu_Write(Ak8963Emu *p_emu, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
	size_t i;

	if (!ak8963Emu_Alive(p_emu)) return IR_ERROR;
	if (isize != 1) return IR_ERROR;

	for (i = 0; i < size; i++) {
		switch (iaddr + i) {
		case AK8963_REG_CNTL1:
			// Every mode is left through power down, and a driver that goes straight from one to another
			// is caught here rather than refused.
			if ((p_data[i] & AK8963_MODE_MASK) != AK8963_MODE_POWER_DOWN &&
					(p_emu->cntl1 & AK8963_MODE_MASK) != AK8963_MODE_POWER_DOWN) {
				p_emu->bad_mode_change = TRUE;
			}
			p_emu->cntl1 = p_data[i];
			switch (p_emu->cntl1 & AK8963_MODE_MASK) {
			case AK8963_MODE_SINGLE:
			case AK8963_MODE_SELF_TEST:
			case AK8963_MODE_CONTINUOUS_1:
			case AK8963_MODE_CONTINUOUS_2:
				ak8963Emu_Measure(p_emu);
				break;

			default:
				p_emu->ready = FALSE;
				break;
			}
			break;

		case AK8963_REG_CNTL2:
			if (p_data[i] & AK8963_SRST_MASK) {
				// The reset puts the registers back where they started and leaves the fuse ROM alone.
				p_emu->cntl1 = AK8963_MODE_POWER_DOWN | AK8963_BIT_14;
				p_emu->astc = 0;
				p_emu->ready = FALSE;
				p_emu->resets++;
			}
			break;

		case AK8963_REG_ASTC:
			p_emu->astc = p_data[i];
			break;

		default:
			return IR_ERROR;
		}
	}
	return IR_COMPLETE;
}

static PifI2cReturn ak8963Emu_Read(Ak8963Emu *p_emu, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
	size_t i;

	if (!ak8963Emu_Alive(p_emu)) return IR_ERROR;
	if (isize != 1) return IR_ERROR;

	// A run of registers, one after the other, which is how the device answers one.
	for (i = 0; i < size; i++) {
		if (!ak8963Emu_ReadReg(p_emu, (uint8_t)(iaddr + i), p_data + i)) return IR_ERROR;
	}
	return IR_COMPLETE;
}


#endif  // AK8963_EMU_H
