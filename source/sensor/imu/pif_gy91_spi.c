// SPDX-License-Identifier: BSD-3-Clause
#include "core/pif_log.h"
#include "sensor/imu/pif_gy91_spi.h"

#include <string.h>


/**
 * @fn _mpuDevice
 * @brief The SPI device the MPU is, which is what its clock is set on.
 * @param p_owner Pointer to the owner instance.
 * @return The device, or NULL when the MPU is not attached.
 */
static PifSpiDevice *_mpuDevice(PifGy91 *p_owner)
{
	return p_owner->_mpu._p_device ? (PifSpiDevice *)p_owner->_mpu._p_device->_p_context : NULL;
}

BOOL pifGy91Spi_Detect(PifSpiPort *p_port, PifContext *p_context)
{
	uint8_t data;
	PifSpiRegDevice *p_reg;

	p_reg = pifSpiDevice_Reg(pifSpiPort_TemporaryDevice(p_port, PIF_GY91_SPI_INIT_HZ, SDT_REG, p_context));
	if (!p_reg) return FALSE;
	p_reg->iaddr_read_bit = MPU6500_SPI_READ_BIT;

	if (!pifDeviceReg_ReadRegByte(&p_reg->reg, MPU6500_REG_WHO_AM_I, &data)) return FALSE;
	if (!pifGy91_IsImu(data)) return FALSE;
#ifndef PIF_NO_LOG
	pifLog_Printf(LT_INFO, "GY91 Ident: %Xh", data);
#endif
	return TRUE;
}

BOOL pifGy91Spi_Init(PifGy91 *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_imu_context,
		PifContext *p_baro_context, PifGy91Param *p_param, PifImuSensor *p_imu_sensor)
{
	BOOL done;

	if (!p_owner || !p_port || !p_imu_sensor) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifGy91));

	if (!pifMpu6500Spi_Init(&p_owner->_mpu, PIF_ID_AUTO, p_port, p_imu_context, p_imu_sensor)) goto fail;

	if (p_baro_context) {
		if (!pifBmp280Spi_Init(&p_owner->_bmp280, PIF_ID_AUTO, p_port, p_baro_context)) goto fail;
	}

	// The MPU driver has left the clock where it reads its sensor registers. What follows writes
	// configuration registers, the auxiliary master among them, and the chip takes those slowly.
	if (!pifSpiDevice_SetClock(_mpuDevice(p_owner), PIF_GY91_SPI_INIT_HZ)) goto fail;

	done = pifGy91_Config(p_owner, id, p_param, p_imu_sensor);

	// Configuration is over either way, so the slow clock gives way again to the fast one the sensor and
	// external sensor registers are read at.
	if (!pifSpiDevice_SetClock(_mpuDevice(p_owner), PIF_GY91_SPI_HZ)) goto fail;
	if (!done) goto fail;
	return TRUE;

fail:
	pifGy91Spi_Clear(p_owner);
	return FALSE;
}

BOOL pifGy91Spi_Clear(PifGy91 *p_owner)
{
	BOOL result = TRUE;

	pifGy91_Detach(p_owner);

	if (p_owner->_bmp280._p_device && !pifBmp280Spi_Clear(&p_owner->_bmp280)) result = FALSE;
	if (!pifMpu6500Spi_Clear(&p_owner->_mpu)) result = FALSE;
	return result;
}
