// SPDX-License-Identifier: BSD-3-Clause
#include "sensor/baro/pif_bmp388_i2c.h"
#include "sensor/imu/pif_bmx160_i2c.h"
#include "sensor/imu/pif_sen0252.h"

#include <string.h>


/**
 * @fn _setupImu
 * @brief Puts the gyroscope, the accelerometer and the magnetometer into the state the parameters ask for.
 *        Their ranges reach the IMU sensor through the setters, so its gains follow.
 * @param p_owner Pointer to the owner instance.
 * @param p_param Settings of the chips, or NULL for their defaults.
 * @return TRUE on success, FALSE on failure.
 */
static BOOL _setupImu(PifSen0252 *p_owner, PifSen0252Param *p_param)
{
	if (!p_param) return TRUE;

	if (p_param->bmx160_acc_odr) {
		if (!pifBmx160_SetAccelConf(&p_owner->_bmx160, p_param->bmx160_acc_odr,
				p_param->bmx160_acc_bwp)) return FALSE;
	}
	if (p_param->bmx160_gyr_odr) {
		if (!pifBmx160_SetGyroConf(&p_owner->_bmx160, p_param->bmx160_gyr_odr,
				p_param->bmx160_gyr_bwp)) return FALSE;
	}

	// 0 is not one of the settings of the chip, so it says to keep the range the reset left behind.
	if (p_param->bmx160_acc_range) {
		if (!pifBmx160_SetAccelRange(&p_owner->_bmx160, p_param->bmx160_acc_range)) return FALSE;
	}
	// 0 is BMX160_GYR_RANGE_2000DPS, which the chip is in already, so this one is always written.
	if (!pifBmx160_SetGyroRange(&p_owner->_bmx160, p_param->bmx160_gyr_range)) return FALSE;

	// Only on a module whose die answered: pifBmx160_Config() leaves _has_mag FALSE otherwise, and the
	// setup below would write to an interface with nothing behind it.
	if (p_param->bmx160_mag_odr && p_owner->_bmx160._has_mag) {
		if (!pifBmx160_SetupMag(&p_owner->_bmx160, p_param->bmx160_mag_odr)) return FALSE;
	}
	return TRUE;
}

/**
 * @fn _setupBaro
 * @brief Puts the barometer into the state the parameters ask for, and adds its reading task when one was
 *        asked for. Does nothing when no barometer was attached.
 * @param p_owner Pointer to the owner instance.
 * @param p_param Settings of the chips, or NULL for their defaults.
 * @return TRUE on success, FALSE on failure.
 */
static BOOL _setupBaro(PifSen0252 *p_owner, PifSen0252Param *p_param)
{
	if (!p_owner->_bmp388._p_device || !p_param) return TRUE;

	if (p_param->bmp388_osr_p || p_param->bmp388_osr_t) {
		if (!pifBmp388_SetOverSamplingRate(&p_owner->_bmp388, p_param->bmp388_osr_p,
				p_param->bmp388_osr_t)) return FALSE;
	}
	if (!pifBmp388_SetFilter(&p_owner->_bmp388, p_param->bmp388_filter)) return FALSE;

	if (!p_param->bmp388_evt_read) return TRUE;

	return pifBmp388_AttachTaskForReading(&p_owner->_bmp388, PIF_ID_AUTO, p_param->bmp388_read_period,
			p_param->bmp388_evt_read, FALSE, NULL);
}

BOOL pifSen0252_Detect(PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context)
{
	return pifBmx160I2c_Detect(p_i2c, addr, p_context);
}

BOOL pifSen0252_Init(PifSen0252 *p_owner, PifId id, PifI2cPort *p_i2c, uint8_t imu_addr, uint8_t baro_addr,
		PifContext *p_context, PifSen0252Param *p_param, PifImuSensor *p_imu_sensor)
{
	if (!p_owner || !p_i2c || !p_imu_sensor) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifSen0252));

	if (!pifBmx160I2c_Init(&p_owner->_bmx160, PIF_ID_AUTO, p_i2c, imu_addr, p_context,
			p_imu_sensor)) goto fail;

	if (baro_addr) {
		if (!pifBmp388I2c_Init(&p_owner->_bmp388, PIF_ID_AUTO, p_i2c, baro_addr, p_context)) goto fail;
	}

	if (!_setupImu(p_owner, p_param)) goto fail;
	if (!_setupBaro(p_owner, p_param)) goto fail;

	if (id == PIF_ID_AUTO) id = pif_id++;
	p_owner->_id = id;
	return TRUE;

fail:
	pifSen0252_Clear(p_owner);
	return FALSE;
}

BOOL pifSen0252_HasMag(PifSen0252 *p_owner)
{
	return p_owner->_bmx160._has_mag;
}

void pifSen0252_Clear(PifSen0252 *p_owner)
{
	if (p_owner->_bmp388._p_device) pifBmp388I2c_Clear(&p_owner->_bmp388);
	pifBmx160I2c_Clear(&p_owner->_bmx160);
}
