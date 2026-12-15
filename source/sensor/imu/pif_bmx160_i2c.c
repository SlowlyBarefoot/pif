// SPDX-License-Identifier: BSD-3-Clause
#include "sensor/imu/pif_bmx160_i2c.h"

#include <string.h>


BOOL pifBmx160I2c_Detect(PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context)
{
	uint8_t data;
	PifI2cDevice *p_device;

	p_device = pifI2cPort_TemporaryDevice(p_i2c, addr, p_context);

	if (!pifDeviceReg_ReadRegByte((PifDeviceReg *)p_device, BMX160_REG_CHIP_ID, &data)) return FALSE;
	return data == BMX160_WHO_AM_I_CONST;
}

BOOL pifBmx160I2c_Init(PifBmx160 *p_owner, PifId id, PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context,
		PifImuSensor *p_imu_sensor)
{
	PifI2cDevice *p_device;

	if (!p_owner || !p_i2c || !p_imu_sensor) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifBmx160));

	p_device = pifI2cPort_AddDevice(p_i2c, PIF_ID_AUTO, addr, p_context);
	if (!p_device) return FALSE;
	p_owner->_p_device = &p_device->parent;

	if (!pifBmx160_Config(p_owner, id, p_imu_sensor)) goto fail;
	return TRUE;

fail:
	pifBmx160I2c_Clear(p_owner);
	return FALSE;
}

void pifBmx160I2c_Clear(PifBmx160 *p_owner)
{
	pifBmx160_Detach(p_owner);

	if (p_owner->_p_device) {
		PifI2cDevice *p_device = (PifI2cDevice *)p_owner->_p_device;

		pifI2cPort_RemoveDevice(p_device->_p_port, p_device);
		p_owner->_p_device = NULL;
	}
}
