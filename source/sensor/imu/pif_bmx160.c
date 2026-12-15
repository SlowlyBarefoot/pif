// SPDX-License-Identifier: BSD-3-Clause
#include "core/pif_log.h"
#include "sensor/imu/pif_bmx160.h"


// What the chip is left measuring at. The gyroscope at 1600Hz with the normal filter is what a 1kHz flight
// loop wants under it; the accelerometer is read once per loop as well and 800Hz is the rate above it.
#define BMX160_DEFAULT_ACC_CONF		(BMX160_ACC_ODR_800HZ | BMX160_ACC_BWP_NORMAL)
#define BMX160_DEFAULT_GYR_CONF		(BMX160_GYR_ODR_1600HZ | BMX160_GYR_BWP_NORMAL)

/// Nominal sensitivity of the magnetometer die: 0.3uT per LSB, and 1 Gauss is 100uT.
#define BMX160_MAG_LSB_PER_GAUSS	(100.0f / 0.3f)


/**
 * @fn _command
 * @brief Writes one command to CMD and waits for the power mode it asks for to show up in PMU_STATUS.
 *        A command written while the chip is still changing mode is dropped, so every one of them is
 *        waited out here rather than covered by a delay at the call.
 * @param p_owner Pointer to the owner instance.
 * @param cmd Command to write.
 * @param mask Field of PMU_STATUS the command moves.
 * @param want What that field is to read.
 * @return TRUE once the mode was reached, FALSE on a failed transfer or when it was not reached in time.
 */
static BOOL _command(PifBmx160 *p_owner, PifBmx160Cmd cmd, uint8_t mask, uint8_t want)
{
	uint8_t data;
	int i;

	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, BMX160_REG_CMD, (uint8_t)cmd)) return FALSE;

	// The waits here hold the CPU on purpose: this runs once at start-up. The register is read before the
	// first of them, so that a platform that leaves the delay out still asks once.
	for (i = 0; ; i++) {
		if (!pifDeviceReg_ReadRegByte(p_owner->_p_device, BMX160_REG_PMU_STATUS, &data)) return FALSE;
		if ((data & mask) == want) return TRUE;
		if (i >= PIF_BMX160_PMU_TIMEOUT_MS) break;
		pif_Delay1ms(PIF_BMX160_PMU_POLL_MS);
	}
	pif_error = E_TIMEOUT;
	return FALSE;
}

/**
 * @fn _changeGyroRange
 * @brief Sets the gyro gain for a GYR_RANGE setting: 16.4 LSB/dps at 2000dps, doubling with each halving
 *        of the range.
 * @param p_imu_sensor Pointer to imu sensor.
 * @param range GYR_RANGE setting.
 */
static void _changeGyroRange(PifImuSensor *p_imu_sensor, uint8_t range)
{
	if (p_imu_sensor) p_imu_sensor->_gyro_gain = 16.4f * (1 << range);
}

/**
 * @fn _changeAccelRange
 * @brief Sets the accelerometer gain for an ACC_RANGE setting: 16384 LSB/g at 2g, halving with each
 *        doubling of the range. The settings are not a scale, so they are looked up.
 * @param p_imu_sensor Pointer to imu sensor.
 * @param range ACC_RANGE setting.
 */
static void _changeAccelRange(PifImuSensor *p_imu_sensor, uint8_t range)
{
	float gain;

	if (!p_imu_sensor) return;

	switch (range) {
	case BMX160_ACC_RANGE_2G:	gain = 16384.0f; break;
	case BMX160_ACC_RANGE_4G:	gain = 8192.0f; break;
	case BMX160_ACC_RANGE_8G:	gain = 4096.0f; break;
	case BMX160_ACC_RANGE_16G:	gain = 2048.0f; break;
	default:					return;		// a reserved setting says nothing about the gain
	}
	p_imu_sensor->_accel_gain = gain;
}

/**
 * @fn _setupSensors
 * @brief Brings the accelerometer and the gyroscope into normal mode and sets their rate and filter.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE on success, FALSE on failure.
 */
static BOOL _setupSensors(PifBmx160 *p_owner)
{
	if (!_command(p_owner, BMX160_CMD_ACC_NORMAL, BMX160_PS_ACC_PMU_MASK,
			BMX160_PS_ACC_PMU(BMX160_PMU_NORMAL))) return FALSE;

	if (!_command(p_owner, BMX160_CMD_GYR_NORMAL, BMX160_PS_GYR_PMU_MASK,
			BMX160_PS_GYR_PMU(BMX160_PMU_NORMAL))) return FALSE;

	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, BMX160_REG_ACC_CONF, BMX160_DEFAULT_ACC_CONF)) return FALSE;
	return pifDeviceReg_WriteRegByte(p_owner->_p_device, BMX160_REG_GYR_CONF, BMX160_DEFAULT_GYR_CONF);
}

BOOL pifBmx160_WriteMagReg(PifBmx160 *p_owner, uint8_t reg, uint8_t value)
{
	// The data goes in first and the address carries the write out, so the order of these two is the write
	// itself and not a matter of taste.
	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, BMX160_REG_MAG_IF_3, value)) return FALSE;
	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, BMX160_REG_MAG_IF_2, reg)) return FALSE;

	// Nothing reports when the internal bus has carried it over, so each step is simply left alone for a
	// moment. This runs once at start-up.
	pif_Delay1ms(PIF_BMX160_MAG_DELAY_MS);
	return TRUE;
}

BOOL pifBmx160_SetupMag(PifBmx160 *p_owner, PifBmx160MagOdr mag_odr)
{
	if (!p_owner || !p_owner->_p_device) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// The interface to the die, not the die itself: this is what lets the registers below be reached at all.
	if (!_command(p_owner, BMX160_CMD_MAG_NORMAL, BMX160_PS_MAG_PMU_MASK,
			BMX160_PS_MAG_PMU(BMX160_PMU_NORMAL))) return FALSE;

	// In manual mode the chip stops reading the die by itself and passes the writes below through instead.
	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, BMX160_REG_MAG_IF_0,
			BMX160_MI0_MAG_MANUAL_EN(1))) return FALSE;

	// Out of suspend, then the regular preset of the datasheet -- 9 repetitions on X and Y, 15 on Z, which
	// is the one meant for a compass -- and forced mode, where each measurement is the one the chip asks for.
	if (!pifBmx160_WriteMagReg(p_owner, BMX160_MAG_REG_POWER, BMX160_MAG_POWER_ON)) return FALSE;
	if (!pifBmx160_WriteMagReg(p_owner, BMX160_MAG_REG_REP_XY, BMX160_MAG_REP_XY_REGULAR)) return FALSE;
	if (!pifBmx160_WriteMagReg(p_owner, BMX160_MAG_REG_REP_Z, BMX160_MAG_REP_Z_REGULAR)) return FALSE;
	if (!pifBmx160_WriteMagReg(p_owner, BMX160_MAG_REG_OP_MODE, BMX160_MAG_OP_MODE_FORCED)) return FALSE;

	// Where the automatic read starts, and how fast it runs.
	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, BMX160_REG_MAG_IF_1,
			BMX160_MAG_REG_DATA_X_LSB)) return FALSE;
	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, BMX160_REG_MAG_CONF, (uint8_t)mag_odr)) return FALSE;

	// Manual mode off and a burst of 8: from here the chip reads the three axes and the hall resistance into
	// DATA_0 by itself, and the host only ever reads data registers.
	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, BMX160_REG_MAG_IF_0,
			BMX160_MAG_RD_BURST_8)) return FALSE;

	pif_Delay1ms(PIF_BMX160_MAG_DELAY_MS);
	p_owner->_has_mag = TRUE;
	return TRUE;
}

BOOL pifBmx160_Config(PifBmx160 *p_owner, PifId id, PifImuSensor *p_imu_sensor)
{
	uint8_t data;

	if (!p_owner || !p_imu_sensor || !p_owner->_p_device) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// The waits here hold the CPU on purpose: this runs once at start-up.
	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, BMX160_REG_CMD, BMX160_CMD_SOFT_RESET)) return FALSE;
	pif_Delay1ms(PIF_BMX160_RESET_DELAY_MS);

	// The reset puts the chip back on I2C, and over SPI it is the rising edge of CSB at the end of a read
	// that switches it back, so one read is thrown away before the chip ID is believed.
	if (!pifDeviceReg_ReadRegByte(p_owner->_p_device, BMX160_REG_CHIP_ID, &data)) return FALSE;
	if (!pifDeviceReg_ReadRegByte(p_owner->_p_device, BMX160_REG_CHIP_ID, &data)) return FALSE;
	if (data != BMX160_WHO_AM_I_CONST) {
		pif_error = E_WRONG_DATA;
		return FALSE;
	}

	if (!_setupSensors(p_owner)) return FALSE;

	if (!pifDeviceReg_ReadRegByte(p_owner->_p_device, BMX160_REG_ACC_RANGE, &data)) return FALSE;
	_changeAccelRange(p_imu_sensor, data & BMX160_AR_ACC_RANGE_MASK);
	if (!pifDeviceReg_ReadRegByte(p_owner->_p_device, BMX160_REG_GYR_RANGE, &data)) return FALSE;
	_changeGyroRange(p_imu_sensor, data & BMX160_GR_GYR_RANGE_MASK);

	if (id == PIF_ID_AUTO) id = pif_id++;
	p_owner->_id = id;
	p_owner->temp_scale = 1;
	p_owner->__p_imu_sensor = p_imu_sensor;

	p_imu_sensor->_measure |= IMU_MEASURE_GYROSCOPE | IMU_MEASURE_ACCELERO;

	// All three are CW0: the datasheet draws one set of axes for the whole package, in 5.2 Sensing Axes
	// Orientation, and the register DATA gives MAG_[X-Z], GYR_[X-Z] and ACC_[X-Z] as the x, y and z axis
	// without telling them apart. The die of the magnetometer sits in that same frame, so nothing here has
	// to be turned; what the board does with the package is for pifImuSensor_SetMagAlign() and its two
	// neighbours to say.
	p_imu_sensor->__gyro_info.align = IMUS_ALIGN_CW0_DEG;
	p_imu_sensor->__gyro_info.read = (PifImuSensorRead)pifBmx160_ReadGyro;
	p_imu_sensor->__gyro_info.p_context = (PifContext *)p_owner;

	p_imu_sensor->__accel_info.align = IMUS_ALIGN_CW0_DEG;
	p_imu_sensor->__accel_info.read = (PifImuSensorRead)pifBmx160_ReadAccel;
	p_imu_sensor->__accel_info.p_context = (PifContext *)p_owner;

	// A die that will not be set up is not a reason to give the gyroscope up: the chip is one package, but
	// the magnetometer in it is a device of its own on an internal bus and can be silent on its own.
	if (pifBmx160_SetupMag(p_owner, BMX160_MAG_ODR_100HZ)) {
		p_imu_sensor->_measure |= IMU_MEASURE_MAGNETO;
		p_imu_sensor->_mag_gain = BMX160_MAG_LSB_PER_GAUSS;
		p_imu_sensor->__mag_info.align = IMUS_ALIGN_CW0_DEG;
		p_imu_sensor->__mag_info.read = (PifImuSensorRead)pifBmx160_ReadMag;
		p_imu_sensor->__mag_info.p_context = (PifContext *)p_owner;
	}
#ifndef PIF_NO_LOG
	else {
		pifLog_Printf(LT_WARN, "BMX160 magnetometer: error %d", pif_error);
	}
#endif

	pifImuSensor_ResetGyroCalibration(p_imu_sensor);
	return TRUE;
}

void pifBmx160_Detach(PifBmx160 *p_owner)
{
	PifImuSensor *p_imu_sensor = p_owner->__p_imu_sensor;

	if (!p_imu_sensor) return;

	if (p_imu_sensor->__gyro_info.p_context == (PifContext *)p_owner) {
		p_imu_sensor->_measure &= (uint8_t)~IMU_MEASURE_GYROSCOPE;
		p_imu_sensor->__gyro_info.read = NULL;
		p_imu_sensor->__gyro_info.p_context = NULL;
	}
	if (p_imu_sensor->__accel_info.p_context == (PifContext *)p_owner) {
		p_imu_sensor->_measure &= (uint8_t)~IMU_MEASURE_ACCELERO;
		p_imu_sensor->__accel_info.read = NULL;
		p_imu_sensor->__accel_info.p_context = NULL;
	}
	if (p_imu_sensor->__mag_info.p_context == (PifContext *)p_owner) {
		p_imu_sensor->_measure &= (uint8_t)~IMU_MEASURE_MAGNETO;
		p_imu_sensor->__mag_info.read = NULL;
		p_imu_sensor->__mag_info.p_context = NULL;
	}
	p_owner->_has_mag = FALSE;
	p_owner->__p_imu_sensor = NULL;
}

BOOL pifBmx160_SetGyroConf(PifBmx160 *p_owner, PifBmx160GyrOdr odr, PifBmx160GyrBwp bwp)
{
	if (!p_owner || !p_owner->_p_device) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	return pifDeviceReg_WriteRegByte(p_owner->_p_device, BMX160_REG_GYR_CONF, (uint8_t)(odr | bwp));
}

BOOL pifBmx160_SetAccelConf(PifBmx160 *p_owner, PifBmx160AccOdr odr, PifBmx160AccBwp bwp)
{
	if (!p_owner || !p_owner->_p_device) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	return pifDeviceReg_WriteRegByte(p_owner->_p_device, BMX160_REG_ACC_CONF, (uint8_t)(odr | bwp));
}

BOOL pifBmx160_SetGyroRange(PifBmx160 *p_owner, PifBmx160GyrRange range)
{
	if (!p_owner || !p_owner->_p_device || range > BMX160_GYR_RANGE_125DPS) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, BMX160_REG_GYR_RANGE, (uint8_t)range)) return FALSE;
	_changeGyroRange(p_owner->__p_imu_sensor, (uint8_t)range);
	return TRUE;
}

BOOL pifBmx160_SetAccelRange(PifBmx160 *p_owner, PifBmx160AccRange range)
{
	if (!p_owner || !p_owner->_p_device) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	switch (range) {
	case BMX160_ACC_RANGE_2G:
	case BMX160_ACC_RANGE_4G:
	case BMX160_ACC_RANGE_8G:
	case BMX160_ACC_RANGE_16G:
		break;

	default:
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, BMX160_REG_ACC_RANGE, (uint8_t)range)) return FALSE;
	_changeAccelRange(p_owner->__p_imu_sensor, (uint8_t)range);
	return TRUE;
}

BOOL pifBmx160_ReadGyro(PifBmx160 *p_owner, int16_t *p_gyro)
{
	uint8_t data[6];

	if (!p_owner || !p_gyro) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!pifDeviceReg_ReadRegBytes(p_owner->_p_device, BMX160_REG_DATA_8, data, 6)) return FALSE;

	p_gyro[AXIS_X] = (int16_t)(data[0] | (data[1] << 8));
	p_gyro[AXIS_Y] = (int16_t)(data[2] | (data[3] << 8));
	p_gyro[AXIS_Z] = (int16_t)(data[4] | (data[5] << 8));
	if (p_owner->gyro_scale > 0) {
		p_gyro[AXIS_X] /= p_owner->gyro_scale;
		p_gyro[AXIS_Y] /= p_owner->gyro_scale;
		p_gyro[AXIS_Z] /= p_owner->gyro_scale;
	}
	return TRUE;
}

BOOL pifBmx160_ReadAccel(PifBmx160 *p_owner, int16_t *p_accel)
{
	uint8_t data[6];

	if (!p_owner || !p_accel) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!pifDeviceReg_ReadRegBytes(p_owner->_p_device, BMX160_REG_DATA_14, data, 6)) return FALSE;

	p_accel[AXIS_X] = (int16_t)(data[0] | (data[1] << 8));
	p_accel[AXIS_Y] = (int16_t)(data[2] | (data[3] << 8));
	p_accel[AXIS_Z] = (int16_t)(data[4] | (data[5] << 8));
	if (p_owner->accel_scale > 0) {
		p_accel[AXIS_X] /= p_owner->accel_scale;
		p_accel[AXIS_Y] /= p_owner->accel_scale;
		p_accel[AXIS_Z] /= p_owner->accel_scale;
	}
	return TRUE;
}

/**
 * @fn _parseMag
 * @brief Turns the six measurement bytes of the die into the three axes. X and Y are 13 bits and Z is 15,
 *        each sitting at the top of its register pair with the lowest bits taken by the self test, so each
 *        one is shifted down to what is measurement.
 * @param p_data The six bytes of DATA_0 to DATA_5.
 * @param p_mag Receives the values of the 3 axes.
 */
static void _parseMag(const uint8_t *p_data, int16_t *p_mag)
{
	p_mag[AXIS_X] = (int16_t)(p_data[0] | (p_data[1] << 8)) >> 3;
	p_mag[AXIS_Y] = (int16_t)(p_data[2] | (p_data[3] << 8)) >> 3;
	p_mag[AXIS_Z] = (int16_t)(p_data[4] | (p_data[5] << 8)) >> 1;
}

BOOL pifBmx160_ReadMag(PifBmx160 *p_owner, int16_t *p_mag)
{
	uint8_t data[6];

	if (!p_owner || !p_mag) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!p_owner->_has_mag) {
		pif_error = E_INVALID_STATE;
		return FALSE;
	}

	if (!pifDeviceReg_ReadRegBytes(p_owner->_p_device, BMX160_REG_DATA_0, data, 6)) return FALSE;

	_parseMag(data, p_mag);
	return TRUE;
}

BOOL pifBmx160_ReadAll(PifBmx160 *p_owner, int16_t *p_mag, int16_t *p_gyro, int16_t *p_accel)
{
	uint8_t data[BMX160_DATA_LENGTH];

	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!pifDeviceReg_ReadRegBytes(p_owner->_p_device, BMX160_REG_DATA_0, data,
			BMX160_DATA_LENGTH)) return FALSE;

	if (p_mag) {
		if (!p_owner->_has_mag) {
			pif_error = E_INVALID_STATE;
			return FALSE;
		}
		_parseMag(data, p_mag);
	}

	// Bytes 6 and 7 are the hall resistance of the die, which only its own trimming would have a use for.
	if (p_gyro) {
		p_gyro[AXIS_X] = (int16_t)(data[8] | (data[9] << 8));
		p_gyro[AXIS_Y] = (int16_t)(data[10] | (data[11] << 8));
		p_gyro[AXIS_Z] = (int16_t)(data[12] | (data[13] << 8));
		if (p_owner->gyro_scale > 0) {
			p_gyro[AXIS_X] /= p_owner->gyro_scale;
			p_gyro[AXIS_Y] /= p_owner->gyro_scale;
			p_gyro[AXIS_Z] /= p_owner->gyro_scale;
		}
	}

	if (p_accel) {
		p_accel[AXIS_X] = (int16_t)(data[14] | (data[15] << 8));
		p_accel[AXIS_Y] = (int16_t)(data[16] | (data[17] << 8));
		p_accel[AXIS_Z] = (int16_t)(data[18] | (data[19] << 8));
		if (p_owner->accel_scale > 0) {
			p_accel[AXIS_X] /= p_owner->accel_scale;
			p_accel[AXIS_Y] /= p_owner->accel_scale;
			p_accel[AXIS_Z] /= p_owner->accel_scale;
		}
	}
	return TRUE;
}

BOOL pifBmx160_ReadTemperature(PifBmx160 *p_owner, int16_t *p_temperature)
{
	uint8_t data[2];
	int16_t raw;

	if (!p_owner || !p_temperature) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!pifDeviceReg_ReadRegBytes(p_owner->_p_device, BMX160_REG_TEMPERATURE_0, data, 2)) return FALSE;
	raw = (int16_t)(data[0] | (data[1] << 8));

	// 0x8000 is what the registers hold while there is no valid temperature, which is the case whenever
	// both the accelerometer and the gyroscope are in suspend.
	if (raw == INT16_MIN) {
		pif_error = E_WRONG_DATA;
		return FALSE;
	}

	// 0 is 23 DegC, at 1/512 K per LSB.
	*p_temperature = (int16_t)((23.0f + raw / 512.0f) * p_owner->temp_scale);
	return TRUE;
}
