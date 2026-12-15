// SPDX-License-Identifier: BSD-3-Clause
#include "core/pif_log.h"
#include "sensor/imu/pif_gy91.h"
#include "sensor/mag/pif_ak8963_i2c.h"


/**
 * @fn _setupMpu
 * @brief Puts the gyroscope and the accelerometer into the state the parameters ask for. Their ranges reach
 *        the IMU sensor through the setters, so its gains follow.
 * @param p_owner Pointer to the owner instance.
 * @param p_param Settings of the chips, or NULL for their defaults.
 * @return TRUE on success, FALSE on failure.
 */
static BOOL _setupMpu(PifGy91 *p_owner, PifGy91Param *p_param)
{
	PifDeviceReg *p_device = p_owner->_mpu._p_device;

	if (!p_param) return TRUE;

	if (!pifDeviceReg_WriteRegByte(p_device, MPU6500_REG_SMPLRT_DIV, p_param->mpu6500_smplrt_div)) return FALSE;

	if (!pifDeviceReg_WriteRegBit8(p_device, MPU6500_REG_CONFIG, MPU6500_DLPF_CFG_MASK,
			(uint8_t)p_param->mpu6500_dlpf_cfg)) return FALSE;

	if (!pifMpu6500_SetGyroFsSel(&p_owner->_mpu, p_param->mpu6500_gyro_fs_sel)) return FALSE;
	return pifMpu6500_SetAccelFsSel(&p_owner->_mpu, p_param->mpu6500_accel_fs_sel);
}

/**
 * @fn _setupMag
 * @brief Sets the AK8963 up through the auxiliary I2C master of the MPU, and leaves slave 0 of that master
 *        reading its measurement registers into the external sensor registers once per sample.
 * @param p_owner Pointer to the owner instance.
 * @param p_param Settings of the chips, or NULL for their defaults.
 * @param p_imu_sensor IMU sensor the driver registers its sensors with.
 * @return TRUE on success, FALSE on failure.
 */
static BOOL _setupMag(PifGy91 *p_owner, PifGy91Param *p_param, PifImuSensor *p_imu_sensor)
{
	PifDeviceReg *p_device = p_owner->_mpu._p_device;

	if (!pifMpu6500Aux_Init(&p_owner->_aux, PIF_ID_AUTO, &p_owner->_mpu, AK8963_I2C_ADDR(0),
			p_param ? p_param->mpu6500_i2c_mst_clk : MPU6500_I2C_MST_CLK_400KHZ)) return FALSE;

	// From here the AK8963 is a device like any other, and its own driver sets it up: the reset, the fuse
	// ROM with the deviation of the axes in it, and the mode it is left measuring in.
	p_owner->_ak8963._p_device = &p_owner->_aux.parent;
	if (!pifAk8963_Config(&p_owner->_ak8963, PIF_ID_AUTO, p_imu_sensor)) return FALSE;

	if (p_param && p_param->ak8963_mode != AK8963_MODE_POWER_DOWN) {
		if (!pifAk8963_SetMode(&p_owner->_ak8963, p_param->ak8963_mode, p_param->ak8963_output_bit)) return FALSE;
	}

	// Slave 0 reads the magnetometer from ST1 on, once per sample of the MPU: the status that says a
	// measurement is there, the six measurement registers, and the ST2 that lets the next one through.
	if (!pifDeviceReg_WriteRegByte(p_device, MPU6500_REG_I2C_SLV0_ADDR,
			(uint8_t)(MPU6500_I2C_ID_x(AK8963_I2C_ADDR(0)) | MPU6500_I2C_SLVx_RNW(1)))) return FALSE;

	if (!pifDeviceReg_WriteRegByte(p_device, MPU6500_REG_I2C_SLV0_REG, AK8963_REG_ST1)) return FALSE;

	if (!pifDeviceReg_WriteRegByte(p_device, MPU6500_REG_I2C_SLV0_CTRL,
			(uint8_t)(MPU6500_I2C_SLVx_EN(1) | MPU6500_I2C_SLVx_LENG(GY91_MAG_LENGTH)))) return FALSE;

	// The magnetometer is read out of the MPU from here on, so the IMU sensor gets this driver in place of
	// the one pifAk8963_Config() registered.
	p_imu_sensor->__mag_info.read = (PifImuSensorRead)pifGy91_ReadMag;
	p_imu_sensor->__mag_info.p_context = p_owner;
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
static BOOL _setupBaro(PifGy91 *p_owner, PifGy91Param *p_param)
{
	if (!p_owner->_bmp280._p_device || !p_param) return TRUE;

	if (p_param->bmp280_osrs_p && p_param->bmp280_osrs_t) {
		pifBmp280_SetOverSamplingRate(&p_owner->_bmp280, p_param->bmp280_osrs_p, p_param->bmp280_osrs_t);
	}

	if (!p_param->bmp280_evt_read) return TRUE;

	return pifBmp280_AttachTaskForReading(&p_owner->_bmp280, PIF_ID_AUTO, p_param->bmp280_read_period,
			p_param->bmp280_evt_read, FALSE, NULL);
}

BOOL pifGy91_IsImu(uint8_t who_am_i)
{
	switch (who_am_i) {
	case GY91_IMU_MPU6500:
	case GY91_IMU_MPU9250:
	case GY91_IMU_MPU9255:
		return TRUE;

	default:
		return FALSE;
	}
}

BOOL pifGy91_Config(PifGy91 *p_owner, PifId id, PifGy91Param *p_param, PifImuSensor *p_imu_sensor)
{
	if (!p_owner || !p_imu_sensor || !p_owner->_mpu._p_device) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!pifDeviceReg_ReadRegByte(p_owner->_mpu._p_device, MPU6500_REG_WHO_AM_I, &p_owner->_who_am_i)) return FALSE;

	// What the parameters name is what the board is taken to hold: a clone whose WHO_AM_I does not say what
	// it is can still be driven that way. Left at GY91_IMU_AUTO, the chip has to say so itself.
	if (p_param && p_param->imu != GY91_IMU_AUTO) {
		p_owner->_imu = p_param->imu;
#ifndef PIF_NO_LOG
		if (p_owner->_who_am_i != (uint8_t)p_param->imu) {
			pifLog_Printf(LT_WARN, "GY91 Ident: %Xh, taken as %Xh", p_owner->_who_am_i, (uint8_t)p_param->imu);
		}
#endif
	}
	else {
		if (!pifGy91_IsImu(p_owner->_who_am_i)) {
			pif_error = E_WRONG_DATA;
			return FALSE;
		}
		p_owner->_imu = (PifGy91Imu)p_owner->_who_am_i;
#ifndef PIF_NO_LOG
		pifLog_Printf(LT_INFO, "GY91 Ident: %Xh", p_owner->_who_am_i);
#endif
	}

	if (id == PIF_ID_AUTO) id = pif_id++;
	p_owner->_id = id;
	p_owner->__p_imu_sensor = p_imu_sensor;

	if (!_setupMpu(p_owner, p_param)) return FALSE;

	// An MPU-6500 has no magnetometer in the package, and nothing answers on the auxiliary bus.
	if (pifGy91_HasMag(p_owner)) {
		if (!_setupMag(p_owner, p_param, p_imu_sensor)) return FALSE;
	}

	return _setupBaro(p_owner, p_param);
}

void pifGy91_Detach(PifGy91 *p_owner)
{
	PifImuSensor *p_imu_sensor = p_owner->__p_imu_sensor;

	// Either this board or, if the setup gave up before it got that far, the AK8963 driver under it.
	if (p_imu_sensor && (p_imu_sensor->__mag_info.p_context == (PifContext *)p_owner ||
			p_imu_sensor->__mag_info.p_context == (PifContext *)&p_owner->_ak8963)) {
		p_imu_sensor->_measure &= (uint8_t)~IMU_MEASURE_MAGNETO;
		p_imu_sensor->__mag_info.read = NULL;
		p_imu_sensor->__mag_info.p_context = NULL;
	}

	// The magnetometer is on the auxiliary bus of the MPU and on no port of the host, so it is let go
	// of here rather than removed from one.
	p_owner->_ak8963._p_device = NULL;
	pifMpu6500Aux_Clear(&p_owner->_aux);
}

BOOL pifGy91_HasMag(PifGy91 *p_owner)
{
	return p_owner->_imu == GY91_IMU_MPU9250 || p_owner->_imu == GY91_IMU_MPU9255;
}

BOOL pifGy91_ReadMag(PifGy91 *p_owner, int16_t *p_mag)
{
	uint8_t data[GY91_MAG_LENGTH];
	float value;
	int axis;

	if (!p_owner->_ak8963._p_device) return FALSE;

	if (!pifDeviceReg_ReadRegBytes(p_owner->_mpu._p_device, MPU6500_REG_EXT_SENS_DATA_00, data,
			GY91_MAG_LENGTH)) return FALSE;

	// The bytes are the registers of the AK8963 as they stand: ST1, the three axes LSB first, and ST2.
	if (!(data[0] & AK8963_DRDY_MASK)) return FALSE;
	if (data[7] & AK8963_HOFL_MASK) {
		pif_error = E_WRONG_DATA;
		return FALSE;
	}

	p_mag[AXIS_X] = (int16_t)((data[2] << 8) + data[1]);
	p_mag[AXIS_Y] = (int16_t)((data[4] << 8) + data[3]);
	p_mag[AXIS_Z] = (int16_t)((data[6] << 8) + data[5]);

	// The deviation of an axis goes up to 1.5, which the range of the device leaves no room for at the top
	// of its scale, so the result is held to what an int16_t carries.
	for (axis = 0; axis < AXIS_COUNT; axis++) {
		value = p_mag[axis] * p_owner->_ak8963.scale[axis];
		if (value >= 32767.0f) p_mag[axis] = 32767;
		else if (value <= -32768.0f) p_mag[axis] = -32768;
		else p_mag[axis] = (int16_t)value;
	}
	return TRUE;
}
