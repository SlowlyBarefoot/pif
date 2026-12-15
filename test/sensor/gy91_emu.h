// SPDX-License-Identifier: BSD-3-Clause
// The MPU of a GY-91 in memory: a register file of an MPU-6500 family chip with the auxiliary I2C master
// behind it, and an AK8963 on that bus. What the chip reads as WHO_AM_I is set by the test, so the same
// file stands in for an MPU-6500, an MPU-9250 and an MPU-9255.
//
// The two ways to the auxiliary bus are both modelled, because the driver uses both: slave 4 does one
// register and waits, which is how the magnetometer is set up, and slave 0 reads a run of registers into the
// external sensor registers, which is how a sample arrives. Neither works while the master is off, and the
// chip on the bus answers only at the address the slave was given.
#ifndef GY91_EMU_H
#define GY91_EMU_H

#include "ak8963_emu.h"

#include "sensor/imu/pif_gy91.h"
#include "sensor/mag/pif_ak8963_i2c.h"

#include <string.h>


#define GY91_EMU_REG_COUNT		0x80


typedef struct
{
	uint8_t reg[GY91_EMU_REG_COUNT];	// The register file of the MPU
	Ak8963Emu mag;						// The AK8963 on its auxiliary bus
	BOOL mag_absent;					// Nothing answers on the auxiliary bus, as on an MPU-6500
	int resets;							// Resets the chip was given
	int fail_in;						// Transfers that go through before they all fail, -1 for never
	int transfers;						// Transfers the chip was asked for, failed ones among them
} Gy91Emu;


static void gy91Emu_ResetRegs(Gy91Emu *p_emu)
{
	// What the chip holds after a reset: asleep, and only WHO_AM_I set.
	uint8_t who_am_i = p_emu->reg[MPU6500_REG_WHO_AM_I];

	memset(p_emu->reg, 0, sizeof(p_emu->reg));
	p_emu->reg[MPU6500_REG_WHO_AM_I] = who_am_i;
	p_emu->reg[MPU6500_REG_PWR_MGMT_1] = MPU6500_SLEEP_MASK;
}

static void gy91Emu_Reset(Gy91Emu *p_emu, uint8_t who_am_i)
{
	memset(p_emu, 0, sizeof(Gy91Emu));
	p_emu->reg[MPU6500_REG_WHO_AM_I] = who_am_i;
	gy91Emu_ResetRegs(p_emu);
	ak8963Emu_Reset(&p_emu->mag);
	p_emu->mag_absent = who_am_i != GY91_IMU_MPU9250 && who_am_i != GY91_IMU_MPU9255;
	p_emu->fail_in = -1;
}

// TRUE while the auxiliary master drives the bus of the magnetometer.
static BOOL gy91Emu_MasterOn(Gy91Emu *p_emu)
{
	if (!(p_emu->reg[MPU6500_REG_USER_CTRL] & MPU6500_I2C_MST_EN_MASK)) return FALSE;
	return !(p_emu->reg[MPU6500_REG_INT_PIN_CFG] & MPU6500_BYPASS_EN_MASK);
}

// One transaction of slave 4: the register of the chip on the auxiliary bus, one byte in or out, and the
// done or nack bit the driver waits for.
static void gy91Emu_RunSlave4(Gy91Emu *p_emu)
{
	uint8_t addr = p_emu->reg[MPU6500_REG_I2C_SLV4_ADDR];
	uint8_t reg = p_emu->reg[MPU6500_REG_I2C_SLV4_REG];
	BOOL read = (addr & MPU6500_I2C_SLVx_RNW_MASK) != 0;
	PifI2cReturn result;

	p_emu->reg[MPU6500_REG_I2C_SLV4_CTRL] &= (uint8_t)~MPU6500_I2C_SLV4_EN_MASK;
	p_emu->reg[MPU6500_REG_I2C_MST_STATUS] |= MPU6500_I2C_SLV4_DONE_MASK;

	if (!gy91Emu_MasterOn(p_emu) || p_emu->mag_absent ||
			(addr & MPU6500_I2C_ID_x_MASK) != AK8963_I2C_ADDR(0)) {
		p_emu->reg[MPU6500_REG_I2C_MST_STATUS] |= MPU6500_I2C_SLV4_NACK_MASK;
		return;
	}

	if (read) {
		result = ak8963Emu_Read(&p_emu->mag, reg, 1, &p_emu->reg[MPU6500_REG_I2C_SLV4_DI], 1);
	}
	else {
		result = ak8963Emu_Write(&p_emu->mag, reg, 1, &p_emu->reg[MPU6500_REG_I2C_SLV4_DO], 1);
	}
	if (result != IR_COMPLETE) p_emu->reg[MPU6500_REG_I2C_MST_STATUS] |= MPU6500_I2C_SLV4_NACK_MASK;
}

// What the auxiliary master does between two samples: slave 0 reads its run of registers and leaves the
// bytes in the external sensor registers. A slave 0 set up for anything else leaves zeros.
static void gy91Emu_PumpSlave0(Gy91Emu *p_emu)
{
	uint8_t len = p_emu->reg[MPU6500_REG_I2C_SLV0_CTRL] & MPU6500_I2C_SLVx_LENG_MASK;

	memset(p_emu->reg + MPU6500_REG_EXT_SENS_DATA_00, 0, 24);
	if (!gy91Emu_MasterOn(p_emu) || p_emu->mag_absent) return;
	if (!(p_emu->reg[MPU6500_REG_I2C_SLV0_CTRL] & MPU6500_I2C_SLVx_EN_MASK)) return;
	if (p_emu->reg[MPU6500_REG_I2C_SLV0_ADDR] !=
			(MPU6500_I2C_ID_x(AK8963_I2C_ADDR(0)) | MPU6500_I2C_SLVx_RNW(1))) return;

	(void)ak8963Emu_Read(&p_emu->mag, p_emu->reg[MPU6500_REG_I2C_SLV0_REG], 1,
			p_emu->reg + MPU6500_REG_EXT_SENS_DATA_00, len);
}

static BOOL gy91Emu_Alive(Gy91Emu *p_emu)
{
	p_emu->transfers++;
	if (p_emu->fail_in < 0) return TRUE;
	if (p_emu->fail_in > 0) {
		p_emu->fail_in--;
		return TRUE;
	}
	return FALSE;
}

static PifI2cReturn gy91Emu_Read(Gy91Emu *p_emu, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
	if (!gy91Emu_Alive(p_emu)) return IR_ERROR;
	if (isize != 1 || iaddr + size > GY91_EMU_REG_COUNT) return IR_ERROR;

	// A sample of the magnetometer is as old as the last read of the external sensor registers.
	if (iaddr >= MPU6500_REG_EXT_SENS_DATA_00 && iaddr <= MPU6500_REG_EXT_SENS_DATA_23) {
		gy91Emu_PumpSlave0(p_emu);
	}

	memcpy(p_data, p_emu->reg + iaddr, size);

	// Reading the status of the master is what clears what it reported.
	if (iaddr <= MPU6500_REG_I2C_MST_STATUS && iaddr + size > MPU6500_REG_I2C_MST_STATUS) {
		p_emu->reg[MPU6500_REG_I2C_MST_STATUS] = 0;
	}
	return IR_COMPLETE;
}

static PifI2cReturn gy91Emu_Write(Gy91Emu *p_emu, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
	size_t i;

	if (!gy91Emu_Alive(p_emu)) return IR_ERROR;
	if (isize != 1 || iaddr + size > GY91_EMU_REG_COUNT) return IR_ERROR;

	for (i = 0; i < size; i++) {
		if (iaddr + i == MPU6500_REG_PWR_MGMT_1 && (p_data[i] & MPU6500_DEVICE_RESET_MASK)) {
			gy91Emu_ResetRegs(p_emu);
			p_emu->resets++;
			continue;
		}

		p_emu->reg[iaddr + i] = p_data[i];

		// Letting slave 4 go is what starts its transaction.
		if (iaddr + i == MPU6500_REG_I2C_SLV4_CTRL && (p_data[i] & MPU6500_I2C_SLV4_EN_MASK)) {
			gy91Emu_RunSlave4(p_emu);
		}
	}
	return IR_COMPLETE;
}


#endif  // GY91_EMU_H
