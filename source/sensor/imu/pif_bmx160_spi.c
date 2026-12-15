// SPDX-License-Identifier: BSD-3-Clause
#include "sensor/imu/pif_bmx160_spi.h"

#include <string.h>


#define BMX160_SPI_HZ		10000000	///< Fastest the chip takes on SPI.

/// The chip tells a read from a write by bit 7 of the register address, as every MEMS sensor with a 7-bit
/// address does. It is the chip's own, so it is set here and not left to the board.
#define BMX160_READ_BIT		0x80


BOOL pifBmx160Spi_Detect(PifSpiPort *p_port, PifContext *p_context)
{
	uint8_t data;
	PifSpiRegDevice *p_reg;

	p_reg = pifSpiDevice_Reg(pifSpiPort_TemporaryDevice(p_port, BMX160_SPI_HZ, SDT_REG, p_context));
	if (!p_reg) return FALSE;
	p_reg->iaddr_read_bit = BMX160_READ_BIT;

	// The chip listens on I2C until the rising edge of CSB at the end of a read switches it to SPI, so what
	// this first read returns is not to be trusted.
	if (!pifDeviceReg_ReadRegByte(&p_reg->reg, BMX160_REG_CHIP_ID, &data)) return FALSE;
	if (!pifDeviceReg_ReadRegByte(&p_reg->reg, BMX160_REG_CHIP_ID, &data)) return FALSE;
	return data == BMX160_WHO_AM_I_CONST;
}

BOOL pifBmx160Spi_Init(PifBmx160 *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_context,
		PifImuSensor *p_imu_sensor)
{
	PifSpiRegDevice *p_reg;

	if (!p_owner || !p_port || !p_imu_sensor) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifBmx160));
	p_reg = pifSpiDevice_Reg(pifSpiPort_AddDevice(p_port, PIF_ID_AUTO, BMX160_SPI_HZ, SDT_REG, p_context));
	if (!p_reg) return FALSE;
	p_reg->iaddr_read_bit = BMX160_READ_BIT;

	p_owner->_p_device = &p_reg->reg;

	// pifBmx160_Config() resets the chip, which puts it back on I2C, and reads the chip ID twice for that
	// reason. This read is the one that gets it onto SPI in the first place, before the reset is written.
	{
		uint8_t data;

		if (!pifDeviceReg_ReadRegByte(p_owner->_p_device, BMX160_REG_SPI_WAKE, &data)) goto fail;
	}

	if (!pifBmx160_Config(p_owner, id, p_imu_sensor)) goto fail;
	return TRUE;

fail:
	pifBmx160Spi_Clear(p_owner);
	return FALSE;
}

BOOL pifBmx160Spi_Clear(PifBmx160 *p_owner)
{
	PifSpiDevice *p_device = p_owner->_p_device ? (PifSpiDevice *)p_owner->_p_device->_p_context : NULL;

	// The device goes first: refused, the IMU sensor is left as it was rather than half torn down.
	if (p_device && !pifSpiPort_RemoveDevice(p_device->_p_port, p_device)) return FALSE;
	pifBmx160_Detach(p_owner);
	p_owner->_p_device = NULL;
	return TRUE;
}
