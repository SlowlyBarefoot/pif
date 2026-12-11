// SPDX-License-Identifier: BSD-3-Clause
#include "core/pif_log.h"
#include "sensor/imu/pif_mpu6500_spi.h"

#include <string.h>


/// All the chip takes while its configuration registers are read or written, which is what a probe and the
/// whole of initialization do.
#define MPU6500_SPI_INIT_HZ	1000000
/// What it takes once it is up, for the sensor and interrupt registers the driver reads from then on.
#define MPU6500_SPI_HZ		20000000

/// The chip tells a read from a write by bit 7 of the register address, as every MEMS sensor with a 7-bit
/// address does. It is the chip's own, so it is set here and not left to the board.
#define MPU6500_READ_BIT	0x80


BOOL pifMpu6500Spi_Detect(PifSpiPort *p_port, PifContext *p_context)
{
#ifndef PIF_NO_LOG
	const char ident[] = "MPU6500 Ident: ";
#endif
	uint8_t data;
	PifSpiRegDevice *p_reg;

	p_reg = pifSpiDevice_Reg(pifSpiPort_TemporaryDevice(p_port, MPU6500_SPI_INIT_HZ, SDT_REG, p_context));
	if (!p_reg) return FALSE;
	p_reg->iaddr_read_bit = MPU6500_READ_BIT;

	if (!pifDeviceReg_ReadRegByte(&p_reg->reg, MPU6500_REG_WHO_AM_I, &data)) return FALSE;
	if (data != MPU6500_WHO_AM_I_CONST) return FALSE;
#ifndef PIF_NO_LOG
	pifLog_Printf(LT_INFO, "%s%Xh", ident, data);
#endif
	return TRUE;
}

BOOL pifMpu6500Spi_Init(PifMpu6500 *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_context,
		PifImuSensor *p_imu_sensor)
{
	PifSpiRegDevice *p_reg;

	if (!p_owner || !p_port || !p_imu_sensor) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifMpu6500));
	p_reg = pifSpiDevice_Reg(pifSpiPort_AddDevice(p_port, PIF_ID_AUTO, MPU6500_SPI_INIT_HZ, SDT_REG, p_context));
	if (!p_reg) return FALSE;
	p_reg->iaddr_read_bit = MPU6500_READ_BIT;

	p_owner->_p_device = &p_reg->reg;

	// On SPI the datasheet asks for SIGNAL_PATH_RESET after DEVICE_RESET, each followed by 100ms.
	// Initialization runs before there is anything to schedule, so the waits hold the CPU and
	// nothing is lost by them.
	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, MPU6500_REG_PWR_MGMT_1, MPU6500_DEVICE_RESET(1))) goto fail;
	pif_Delay1ms(100);

	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, MPU6500_REG_SIGNAL_PATH_RESET,
			MPU6500_GYRO_RESET(1) | MPU6500_ACCEL_RESET(1) | MPU6500_TEMP_RESET(1))) goto fail;
	pif_Delay1ms(100);

	// The reset turns the I2C interface back on. Left on, noise on the bus pins can switch the
	// chip into I2C mode, so the datasheet asks to disable it when SPI is used.
	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, MPU6500_REG_USER_CTRL, MPU6500_I2C_IF_DIS(1))) goto fail;

	if (!pifMpu6500_Config(p_owner, id, p_imu_sensor)) goto fail;

	// Configuration is over, so the slow clock the registers needed can give way to the fast one the
	// sensor registers are read at.
	pifSpiDevice_SetClock(&p_reg->parent, MPU6500_SPI_HZ);
	return TRUE;

fail:
	pifMpu6500Spi_Clear(p_owner);
	return FALSE;
}

BOOL pifMpu6500Spi_Clear(PifMpu6500 *p_owner)
{
	PifSpiDevice *p_device = p_owner->_p_device ? (PifSpiDevice *)p_owner->_p_device->_p_context : NULL;

	if (p_device && !pifSpiPort_RemoveDevice(p_device->_p_port, p_device)) return FALSE;
	p_owner->_p_device = NULL;
	return TRUE;
}
