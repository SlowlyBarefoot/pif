// SPDX-License-Identifier: BSD-3-Clause
#include "core/pif_log.h"
#include "sensor/imu/pif_gy91_i2c.h"

#include <string.h>


BOOL pifGy91I2c_Detect(PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context)
{
	uint8_t data;
	PifI2cDevice *p_device;

	p_device = pifI2cPort_TemporaryDevice(p_i2c, addr, p_context);

	if (!pifDeviceReg_ReadRegByte((PifDeviceReg *)p_device, MPU6500_REG_WHO_AM_I, &data)) return FALSE;
	if (!pifGy91_IsImu(data)) return FALSE;
#ifndef PIF_NO_LOG
	pifLog_Printf(LT_INFO, "GY91 Ident: %Xh", data);
#endif
	return TRUE;
}

BOOL pifGy91I2c_Init(PifGy91 *p_owner, PifId id, PifI2cPort *p_i2c, uint8_t imu_addr, uint8_t baro_addr,
		PifContext *p_context, PifGy91Param *p_param, PifImuSensor *p_imu_sensor)
{
	if (!p_owner || !p_i2c || !p_imu_sensor) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifGy91));

	if (!pifMpu6500I2c_Init(&p_owner->_mpu, PIF_ID_AUTO, p_i2c, imu_addr, p_context, p_imu_sensor)) goto fail;

	if (baro_addr) {
		if (!pifBmp280I2c_Init(&p_owner->_bmp280, PIF_ID_AUTO, p_i2c, baro_addr, p_context)) goto fail;
	}

	if (!pifGy91_Config(p_owner, id, p_param, p_imu_sensor)) goto fail;
	return TRUE;

fail:
	pifGy91I2c_Clear(p_owner);
	return FALSE;
}

void pifGy91I2c_Clear(PifGy91 *p_owner)
{
	pifGy91_Detach(p_owner);

	if (p_owner->_bmp280._p_device) pifBmp280I2c_Clear(&p_owner->_bmp280);
	pifMpu6500I2c_Clear(&p_owner->_mpu);
}
