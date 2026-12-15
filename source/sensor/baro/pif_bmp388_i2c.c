// SPDX-License-Identifier: BSD-3-Clause
#include "sensor/baro/pif_bmp388_i2c.h"

#include <string.h>


BOOL pifBmp388I2c_Detect(PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context)
{
	uint8_t data;
	PifI2cDevice *p_device;

	p_device = pifI2cPort_TemporaryDevice(p_i2c, addr, p_context);

	if (!pifDeviceReg_ReadRegByte((PifDeviceReg *)p_device, BMP388_REG_CHIP_ID, &data)) return FALSE;
	return pifBmp388_IsChipId(data);
}

BOOL pifBmp388I2c_Init(PifBmp388 *p_owner, PifId id, PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context)
{
	PifI2cDevice *p_device;

	if (!p_owner || !p_i2c) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifBmp388));

	p_device = pifI2cPort_AddDevice(p_i2c, PIF_ID_AUTO, addr, p_context);
	if (!p_device) return FALSE;
	p_owner->_p_device = &p_device->parent;

	if (!pifBmp388_Config(p_owner, id)) goto fail;
	return TRUE;

fail:
	pifBmp388I2c_Clear(p_owner);
	return FALSE;
}

void pifBmp388I2c_Clear(PifBmp388 *p_owner)
{
	if (p_owner->_p_task) {
		pifTaskManager_Remove(p_owner->_p_task);
		p_owner->_p_task = NULL;
	}
	if (p_owner->_p_device) {
		PifI2cDevice *p_device = (PifI2cDevice *)p_owner->_p_device;

		pifI2cPort_RemoveDevice(p_device->_p_port, p_device);
		p_owner->_p_device = NULL;
	}
}
