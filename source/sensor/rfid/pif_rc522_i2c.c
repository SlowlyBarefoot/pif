// SPDX-License-Identifier: BSD-3-Clause
#include "sensor/rfid/pif_rc522_i2c.h"


/**
 * @fn _read
 * @brief Register read of PifRc522Ops.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register to read.
 * @param p_data Buffer that receives the bytes.
 * @param size Bytes to read.
 * @return TRUE on success, FALSE on failure.
 */
static BOOL _read(PifRc522 *p_owner, uint8_t reg, uint8_t *p_data, uint8_t size)
{
	return pifDeviceReg_ReadRegBytes(p_owner->_p_device, reg, p_data, size);
}

/**
 * @fn _write
 * @brief Register write of PifRc522Ops.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register to write.
 * @param p_data Bytes to write.
 * @param size Bytes to write.
 * @return TRUE on success, FALSE on failure.
 */
static BOOL _write(PifRc522 *p_owner, uint8_t reg, uint8_t *p_data, uint8_t size)
{
	return pifDeviceReg_WriteRegBytes(p_owner->_p_device, reg, p_data, size);
}

static const PifRc522Ops s_ops = { _read, _write };


BOOL pifRc522I2c_Detect(PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context)
{
	uint8_t version;
	PifI2cDevice *p_device;

	if (!p_i2c) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_device = pifI2cPort_TemporaryDevice(p_i2c, addr, p_context);
	if (!p_device) return FALSE;

	if (!pifDeviceReg_ReadRegByte(&p_device->parent, RC522_REG_VERSION, &version)) return FALSE;
	// 0x91 and 0x92 are the NXP versions 1.0 and 2.0; the clones answer with something else again, so
	// only a bus that reads as idle is taken for no chip.
	if (version == 0x00 || version == 0xFF) {
		pif_error = E_CANNOT_FOUND;
		return FALSE;
	}
	return TRUE;
}

BOOL pifRc522I2c_Init(PifRc522 *p_owner, PifId id, PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context,
		const char *name)
{
	PifI2cDevice *p_device;

	if (!p_owner || !p_i2c) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifRc522));

	p_device = pifI2cPort_AddDevice(p_i2c, PIF_ID_AUTO, addr, p_context);
	if (!p_device) return FALSE;
	p_owner->_p_device = &p_device->parent;
	p_owner->__p_ops = &s_ops;

	if (!pifRc522_Config(p_owner, id, name)) goto fail;
	return TRUE;

fail:
	pifRc522I2c_Clear(p_owner);
	return FALSE;
}

void pifRc522I2c_Clear(PifRc522 *p_owner)
{
	pifRc522_Clear(p_owner);
	if (p_owner->_p_device) {
		PifI2cDevice *p_device = (PifI2cDevice *)p_owner->_p_device;

		pifI2cPort_RemoveDevice(p_device->_p_port, p_device);
		p_owner->_p_device = NULL;
	}
}
