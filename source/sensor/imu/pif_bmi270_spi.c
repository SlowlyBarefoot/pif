// SPDX-License-Identifier: BSD-3-Clause
#include "sensor/imu/pif_bmi270_spi.h"

#include <string.h>


#define BMI270_SPI_HZ		10000000	///< Fastest the chip takes on SPI.

/// The chip tells a read from a write by bit 7 of the register address, as every MEMS sensor with a 7-bit
/// address does. It is the chip's own, so it is set here and not left to the board.
#define BMI270_READ_BIT		0x80


BOOL pifBmi270Spi_Detect(PifSpiPort *p_port, PifContext *p_context)
{
	uint8_t data[2];
	PifSpiRegDevice *p_reg;

	p_reg = pifSpiDevice_Reg(pifSpiPort_TemporaryDevice(p_port, BMI270_SPI_HZ, SDT_REG, p_context));
	if (!p_reg) return FALSE;
	p_reg->iaddr_read_bit = BMI270_READ_BIT;

	// The chip listens on I2C until the rising edge of CSB at the end of a read switches it to
	// SPI, so what this first read returns is not to be trusted.
	if (!pifDeviceReg_ReadRegBytes(&p_reg->reg, BMI270_REG_CHIP_ID, data, 2)) return FALSE;
	if (!pifDeviceReg_ReadRegBytes(&p_reg->reg, BMI270_REG_CHIP_ID, data, 2)) return FALSE;
	return data[1] == BMI270_WHO_AM_I_CONST;
}

BOOL pifBmi270Spi_Init(PifBmi270 *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_context,
		PifImuSensor *p_imu_sensor)
{
	PifSpiRegDevice *p_reg;

	if (!p_owner || !p_port || !p_imu_sensor) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifBmi270));
	p_reg = pifSpiDevice_Reg(pifSpiPort_AddDevice(p_port, PIF_ID_AUTO, BMI270_SPI_HZ, SDT_REG, p_context));
	if (!p_reg) return FALSE;
	p_reg->iaddr_read_bit = BMI270_READ_BIT;

	p_owner->_p_device = &p_reg->reg;
	p_owner->__dummy_read = TRUE;
	if (!pifBmi270_Config(p_owner, id, p_imu_sensor)) goto fail;
	return TRUE;

fail:
	pifBmi270Spi_Clear(p_owner);
	return FALSE;
}

BOOL pifBmi270Spi_Clear(PifBmi270 *p_owner)
{
	PifSpiDevice *p_device = p_owner->_p_device ? (PifSpiDevice *)p_owner->_p_device->_p_context : NULL;

	if (p_device && !pifSpiPort_RemoveDevice(p_device->_p_port, p_device)) return FALSE;
	p_owner->_p_device = NULL;
	return TRUE;
}
