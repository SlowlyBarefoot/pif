// SPDX-License-Identifier: BSD-3-Clause
// The chips of a SEN0252 in memory: a BMX160 as a register file with the BMM150 die behind its indirect
// interface, and a BMP388 as a register file of its own.
//
// What the BMX160 part has to model is the one thing that makes this module different from a GY-86 or a
// GY-91: the die is set up through MAG_IF, where writing the address register is what carries the write
// over, and is read by the chip itself afterwards, so that the host finds the magnetometer sitting in the
// data registers with everything else. Both halves of that are here -- the manual write and the automatic
// read -- and neither works while the magnetometer interface is in suspend.
//
// The BMP388 part answers a forced measurement with the sample the test put in it, and reports it ready
// only once it was asked for.
#ifndef SEN0252_EMU_H
#define SEN0252_EMU_H

#include "communication/pif_i2c.h"
#include "sensor/baro/pif_bmp388.h"
#include "sensor/imu/pif_bmx160.h"

#include <string.h>


#define BMX160_EMU_REG_COUNT	0x80
#define BMM150_EMU_REG_COUNT	0x80
#define BMP388_EMU_REG_COUNT	0x80

/// First of the eight measurement registers of the die, which is where its automatic read starts.
#define BMM150_EMU_DATA			BMX160_MAG_REG_DATA_X_LSB


// ---- The BMM150 die on the internal bus of the BMX160 ----

typedef struct
{
	uint8_t reg[BMM150_EMU_REG_COUNT];	// The register file of the die
	BOOL absent;						// Nothing answers on the internal bus
	int writes;							// Registers written through the indirect interface
} Bmm150Emu;

static void bmm150Emu_Reset(Bmm150Emu *p_emu)
{
	memset(p_emu, 0, sizeof(Bmm150Emu));
}

// What the die measures. The driver shifts each axis down to the bits that are measurement, so the test
// puts the values in the way the die holds them: X and Y 13 bits at the top of their pair, Z 15.
static void bmm150Emu_SetData(Bmm150Emu *p_emu, int16_t x, int16_t y, int16_t z)
{
	uint16_t rx = (uint16_t)(x << 3);
	uint16_t ry = (uint16_t)(y << 3);
	uint16_t rz = (uint16_t)(z << 1);

	p_emu->reg[BMM150_EMU_DATA + 0] = (uint8_t)rx;
	p_emu->reg[BMM150_EMU_DATA + 1] = (uint8_t)(rx >> 8);
	p_emu->reg[BMM150_EMU_DATA + 2] = (uint8_t)ry;
	p_emu->reg[BMM150_EMU_DATA + 3] = (uint8_t)(ry >> 8);
	p_emu->reg[BMM150_EMU_DATA + 4] = (uint8_t)rz;
	p_emu->reg[BMM150_EMU_DATA + 5] = (uint8_t)(rz >> 8);
}


// ---- The BMX160 ----

typedef struct
{
	uint8_t reg[BMX160_EMU_REG_COUNT];	// The register file of the chip
	Bmm150Emu mag;						// The die on its internal bus
	int resets;							// Resets the chip was given
	int fail_in;						// Transfers that go through before they all fail, -1 for never
	int transfers;						// Transfers the chip was asked for, failed ones among them
	int reads;							// Read transfers among them
} Bmx160Emu;

static void bmx160Emu_ResetRegs(Bmx160Emu *p_emu)
{
	// What the chip holds after a reset: every sensor in suspend, the ranges and rates at their power-on
	// values, and MAG_IF as the datasheet gives it: the manual mode already on, the read address at the
	// first measurement register of the die and the write address at its mode register.
	memset(p_emu->reg, 0, sizeof(p_emu->reg));
	p_emu->reg[BMX160_REG_CHIP_ID] = BMX160_WHO_AM_I_CONST;
	p_emu->reg[BMX160_REG_ACC_CONF] = BMX160_ACC_ODR_100HZ | BMX160_ACC_BWP_NORMAL;
	p_emu->reg[BMX160_REG_ACC_RANGE] = BMX160_ACC_RANGE_2G;
	p_emu->reg[BMX160_REG_GYR_CONF] = BMX160_GYR_ODR_100HZ | BMX160_GYR_BWP_NORMAL;
	p_emu->reg[BMX160_REG_GYR_RANGE] = BMX160_GYR_RANGE_2000DPS;
	p_emu->reg[BMX160_REG_MAG_IF_0] = BMX160_MI0_MAG_MANUAL_EN(1);
	p_emu->reg[BMX160_REG_MAG_IF_1] = BMX160_MAG_REG_DATA_X_LSB;
	p_emu->reg[BMX160_REG_MAG_IF_2] = BMX160_MAG_REG_OP_MODE;
	// 0x8000 is what the registers hold while no sensor measures.
	p_emu->reg[BMX160_REG_TEMPERATURE_0] = 0x00;
	p_emu->reg[BMX160_REG_TEMPERATURE_0 + 1] = 0x80;
}

static void bmx160Emu_Reset(Bmx160Emu *p_emu)
{
	memset(p_emu, 0, sizeof(Bmx160Emu));
	bmx160Emu_ResetRegs(p_emu);
	bmm150Emu_Reset(&p_emu->mag);
	p_emu->fail_in = -1;
}

// TRUE while the host, and not the chip, drives the internal bus.
static BOOL bmx160Emu_ManualOn(Bmx160Emu *p_emu)
{
	return (p_emu->reg[BMX160_REG_MAG_IF_0] & BMX160_MI0_MAG_MANUAL_EN_MASK) != 0;
}

// TRUE while the magnetometer interface is out of suspend.
static BOOL bmx160Emu_MagIfOn(Bmx160Emu *p_emu)
{
	return (p_emu->reg[BMX160_REG_PMU_STATUS] & BMX160_PS_MAG_PMU_MASK) ==
			BMX160_PS_MAG_PMU(BMX160_PMU_NORMAL);
}

// What the chip does between two samples: it reads the burst of the die into DATA_0 and on. A chip in
// manual mode, in suspend, or with nothing on its bus leaves those registers as they are.
static void bmx160Emu_PumpMag(Bmx160Emu *p_emu)
{
	uint8_t burst = p_emu->reg[BMX160_REG_MAG_IF_0] & BMX160_MI0_MAG_RD_BURST_MASK;
	uint8_t len;

	if (bmx160Emu_ManualOn(p_emu) || !bmx160Emu_MagIfOn(p_emu) || p_emu->mag.absent) return;

	switch (burst) {
	case BMX160_MAG_RD_BURST_1:	len = 1; break;
	case BMX160_MAG_RD_BURST_2:	len = 2; break;
	case BMX160_MAG_RD_BURST_6:	len = 6; break;
	default:					len = 8; break;
	}
	memcpy(p_emu->reg + BMX160_REG_DATA_0, p_emu->mag.reg + p_emu->reg[BMX160_REG_MAG_IF_1], len);
}

static BOOL bmx160Emu_Alive(Bmx160Emu *p_emu)
{
	p_emu->transfers++;
	if (p_emu->fail_in < 0) return TRUE;
	if (p_emu->fail_in > 0) {
		p_emu->fail_in--;
		return TRUE;
	}
	return FALSE;
}

static PifI2cReturn bmx160Emu_Read(Bmx160Emu *p_emu, uint32_t iaddr, uint8_t isize, uint8_t *p_data,
		size_t size)
{
	if (!bmx160Emu_Alive(p_emu)) return IR_ERROR;
	if (isize != 1 || iaddr + size > BMX160_EMU_REG_COUNT) return IR_ERROR;
	p_emu->reads++;

	// A sample of the magnetometer is as old as the last read of the data registers.
	if (iaddr <= BMX160_REG_DATA_6 + 1 && iaddr + size > BMX160_REG_DATA_0) bmx160Emu_PumpMag(p_emu);

	memcpy(p_data, p_emu->reg + iaddr, size);
	return IR_COMPLETE;
}

static PifI2cReturn bmx160Emu_Write(Bmx160Emu *p_emu, uint32_t iaddr, uint8_t isize, uint8_t *p_data,
		size_t size)
{
	size_t i;

	if (!bmx160Emu_Alive(p_emu)) return IR_ERROR;
	if (isize != 1 || iaddr + size > BMX160_EMU_REG_COUNT) return IR_ERROR;

	for (i = 0; i < size; i++) {
		uint32_t reg = iaddr + i;
		uint8_t value = p_data[i];

		if (reg == BMX160_REG_CMD) {
			switch (value) {
			case BMX160_CMD_SOFT_RESET:
				bmx160Emu_ResetRegs(p_emu);
				p_emu->resets++;
				break;

			case BMX160_CMD_ACC_NORMAL:
				p_emu->reg[BMX160_REG_PMU_STATUS] = (uint8_t)
						((p_emu->reg[BMX160_REG_PMU_STATUS] & ~BMX160_PS_ACC_PMU_MASK) |
						BMX160_PS_ACC_PMU(BMX160_PMU_NORMAL));
				break;

			case BMX160_CMD_GYR_NORMAL:
				p_emu->reg[BMX160_REG_PMU_STATUS] = (uint8_t)
						((p_emu->reg[BMX160_REG_PMU_STATUS] & ~BMX160_PS_GYR_PMU_MASK) |
						BMX160_PS_GYR_PMU(BMX160_PMU_NORMAL));
				break;

			case BMX160_CMD_MAG_NORMAL:
				// A package whose die does not answer leaves the interface where it was, which is what
				// the driver has to give the magnetometer up on.
				if (p_emu->mag.absent) break;
				p_emu->reg[BMX160_REG_PMU_STATUS] = (uint8_t)
						((p_emu->reg[BMX160_REG_PMU_STATUS] & ~BMX160_PS_MAG_PMU_MASK) |
						BMX160_PS_MAG_PMU(BMX160_PMU_NORMAL));
				break;

			default:
				break;
			}
			p_emu->reg[BMX160_REG_CMD] = value;
			continue;
		}

		p_emu->reg[reg] = value;

		// Writing the address register is what carries a manual write over the internal bus.
		if (reg == BMX160_REG_MAG_IF_2 && bmx160Emu_ManualOn(p_emu) && bmx160Emu_MagIfOn(p_emu) &&
				!p_emu->mag.absent) {
			p_emu->mag.reg[value] = p_emu->reg[BMX160_REG_MAG_IF_3];
			p_emu->mag.writes++;
		}
	}
	return IR_COMPLETE;
}


// ---- The BMP388 ----

typedef struct
{
	uint8_t reg[BMP388_EMU_REG_COUNT];	// The register file of the chip
	int resets;							// Resets the chip was given
	int measurements;					// Forced measurements it was asked for
	int fail_in;						// Transfers that go through before they all fail, -1 for never
	int transfers;						// Transfers the chip was asked for, failed ones among them
	uint32_t raw_pressure;				// What the next measurement reports
	uint32_t raw_temperature;
} Bmp388Emu;

static void bmp388Emu_ResetRegs(Bmp388Emu *p_emu)
{
	uint8_t calib[BMP388_CALIB_LENGTH];

	// The trimming survives a reset: it is read out of NVM, not set by the host.
	memcpy(calib, p_emu->reg + BMP388_REG_CALIB_DATA, sizeof(calib));
	memset(p_emu->reg, 0, sizeof(p_emu->reg));
	memcpy(p_emu->reg + BMP388_REG_CALIB_DATA, calib, sizeof(calib));
	p_emu->reg[BMP388_REG_CHIP_ID] = BMP388_WHO_AM_I_CONST;
	p_emu->reg[BMP388_REG_STATUS] = BMP388_S_CMD_RDY_MASK;
}

static void bmp388Emu_Reset(Bmp388Emu *p_emu)
{
	memset(p_emu, 0, sizeof(Bmp388Emu));
	bmp388Emu_ResetRegs(p_emu);
	p_emu->fail_in = -1;
}

// The 21 bytes of the trimming, as the chip would have read them out of its NVM.
static void bmp388Emu_SetCalib(Bmp388Emu *p_emu, const uint8_t *p_calib)
{
	memcpy(p_emu->reg + BMP388_REG_CALIB_DATA, p_calib, BMP388_CALIB_LENGTH);
}

static BOOL bmp388Emu_Alive(Bmp388Emu *p_emu)
{
	p_emu->transfers++;
	if (p_emu->fail_in < 0) return TRUE;
	if (p_emu->fail_in > 0) {
		p_emu->fail_in--;
		return TRUE;
	}
	return FALSE;
}

static PifI2cReturn bmp388Emu_Read(Bmp388Emu *p_emu, uint32_t iaddr, uint8_t isize, uint8_t *p_data,
		size_t size)
{
	if (!bmp388Emu_Alive(p_emu)) return IR_ERROR;
	if (isize != 1 || iaddr + size > BMP388_EMU_REG_COUNT) return IR_ERROR;

	memcpy(p_data, p_emu->reg + iaddr, size);

	// Reading the sample is what makes room for the next one.
	if (iaddr <= BMP388_REG_DATA_0 + 5 && iaddr + size > BMP388_REG_DATA_0) {
		p_emu->reg[BMP388_REG_STATUS] &= (uint8_t)~(BMP388_S_DRDY_PRESS_MASK | BMP388_S_DRDY_TEMP_MASK);
	}
	return IR_COMPLETE;
}

static PifI2cReturn bmp388Emu_Write(Bmp388Emu *p_emu, uint32_t iaddr, uint8_t isize, uint8_t *p_data,
		size_t size)
{
	size_t i;

	if (!bmp388Emu_Alive(p_emu)) return IR_ERROR;
	if (isize != 1 || iaddr + size > BMP388_EMU_REG_COUNT) return IR_ERROR;

	for (i = 0; i < size; i++) {
		uint32_t reg = iaddr + i;
		uint8_t value = p_data[i];

		if (reg == BMP388_REG_CMD && value == BMP388_CMD_SOFT_RESET) {
			bmp388Emu_ResetRegs(p_emu);
			p_emu->resets++;
			continue;
		}

		p_emu->reg[reg] = value;

		// Forced mode starts one measurement, which this chip finishes before the next transfer.
		if (reg == BMP388_REG_PWR_CTRL && (value & BMP388_MODE_MASK) == BMP388_MODE_FORCED) {
			p_emu->measurements++;
			p_emu->reg[BMP388_REG_DATA_0 + 0] = (uint8_t)p_emu->raw_pressure;
			p_emu->reg[BMP388_REG_DATA_0 + 1] = (uint8_t)(p_emu->raw_pressure >> 8);
			p_emu->reg[BMP388_REG_DATA_0 + 2] = (uint8_t)(p_emu->raw_pressure >> 16);
			p_emu->reg[BMP388_REG_DATA_0 + 3] = (uint8_t)p_emu->raw_temperature;
			p_emu->reg[BMP388_REG_DATA_0 + 4] = (uint8_t)(p_emu->raw_temperature >> 8);
			p_emu->reg[BMP388_REG_DATA_0 + 5] = (uint8_t)(p_emu->raw_temperature >> 16);
			p_emu->reg[BMP388_REG_STATUS] |= BMP388_S_DRDY_PRESS_MASK | BMP388_S_DRDY_TEMP_MASK;
			// Forced mode falls back to sleep when the measurement is over.
			p_emu->reg[BMP388_REG_PWR_CTRL] = (uint8_t)
					((value & ~BMP388_MODE_MASK) | BMP388_MODE_SLEEP);
		}
	}
	return IR_COMPLETE;
}


#endif  // SEN0252_EMU_H
