// SPDX-License-Identifier: BSD-3-Clause
#include "core/pif_log.h"
#include "sensor/mag/pif_ak8963.h"


// The sensitivity of each resolution in LSb per Gauss. The datasheet gives it as 0.15uT per LSb at 16 bit and
// 0.6uT at 14 bit, and a Gauss is 100uT.
#define AK8963_GAIN_16BIT				(100.0f / 0.15f)
#define AK8963_GAIN_14BIT				(100.0f / 0.6f)

// What the field of the self test comes to, as the datasheet tabulates it: X and Y within this much of zero,
// Z between the two limits below, after the deviation of the axes is taken out.
#define AK8963_SELF_TEST_XY_16BIT		200
#define AK8963_SELF_TEST_Z_MIN_16BIT	(-3200)
#define AK8963_SELF_TEST_Z_MAX_16BIT	(-800)
#define AK8963_SELF_TEST_XY_14BIT		50
#define AK8963_SELF_TEST_Z_MIN_14BIT	(-800)
#define AK8963_SELF_TEST_Z_MAX_14BIT	(-200)


/**
 * @fn _gainLsb
 * @brief The sensitivity of a resolution in LSb per Gauss.
 * @param output_bit Resolution the measurements come out at.
 * @return LSb per Gauss.
 */
static float _gainLsb(PifAk8963Bit output_bit)
{
	return output_bit == AK8963_BIT_16 ? AK8963_GAIN_16BIT : AK8963_GAIN_14BIT;
}

/**
 * @fn _writeCntl1
 * @brief Writes the mode and the resolution, through power down as the datasheet asks: no mode may be
 *        entered from another one, and the device needs a moment in power down in between.
 * @param p_owner Pointer to the owner instance.
 * @param cntl1 Mode and resolution, ORed together.
 * @return TRUE on success, FALSE on failure.
 */
static BOOL _writeCntl1(PifAk8963 *p_owner, uint8_t cntl1)
{
	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, AK8963_REG_CNTL1,
			(uint8_t)(AK8963_MODE_POWER_DOWN | (cntl1 & AK8963_BIT_MASK)))) return FALSE;
	pif_Delay1us(PIF_AK8963_MODE_DELAY_US);

	if ((cntl1 & AK8963_MODE_MASK) != AK8963_MODE_POWER_DOWN) {
		if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, AK8963_REG_CNTL1, cntl1)) return FALSE;
	}
	p_owner->_cntl1 = cntl1;
	return TRUE;
}

/**
 * @fn _adjust
 * @brief Applies the deviation of one axis to what it measured. The deviation goes up to 1.5, which the
 *        range of the device leaves no room for at the top of its scale, so the result is held to what an
 *        int16_t can carry.
 * @param scale Multiplier of the axis.
 * @param raw Value the axis measured.
 * @return The value with the deviation taken out.
 */
static int16_t _adjust(float scale, int16_t raw)
{
	float value = raw * scale;

	if (value >= 32767.0f) return 32767;
	if (value <= -32768.0f) return -32768;
	return (int16_t)value;
}

/**
 * @fn _convert
 * @brief Turns the seven measurement registers into the three axes, with the deviation of the axes taken out.
 * @param p_owner Pointer to the owner instance.
 * @param p_data The six data registers and the ST2 behind them.
 * @param p_mag Receives the values of the 3 axes.
 * @return TRUE on success, FALSE when the field was past the range of the device, which leaves the
 *         measurement meaningless.
 */
static BOOL _convert(PifAk8963 *p_owner, uint8_t *p_data, int16_t *p_mag)
{
	// ST2 is the last of the registers on purpose: reading it is what lets the device measure again, and it
	// is also where it reports a measurement that ran past its range.
	if (p_data[6] & AK8963_HOFL_MASK) {
		pif_error = E_WRONG_DATA;
		return FALSE;
	}

	// Six registers from HXL on, each axis LSB first, in the order X, Y, Z.
	p_mag[AXIS_X] = _adjust(p_owner->scale[AXIS_X], (int16_t)((p_data[1] << 8) + p_data[0]));
	p_mag[AXIS_Y] = _adjust(p_owner->scale[AXIS_Y], (int16_t)((p_data[3] << 8) + p_data[2]));
	p_mag[AXIS_Z] = _adjust(p_owner->scale[AXIS_Z], (int16_t)((p_data[5] << 8) + p_data[4]));
	return TRUE;
}

/**
 * @fn _waitMeasurement
 * @brief Waits for the measurement the device is making and reads it.
 * @param p_owner Pointer to the owner instance.
 * @param p_mag Receives the values of the 3 axes.
 * @return TRUE on success, FALSE when a transfer failed, the device did not measure in time, or the field
 *         was past its range.
 */
static BOOL _waitMeasurement(PifAk8963 *p_owner, int16_t *p_mag)
{
	uint32_t start_time = pif_cumulative_timer1ms;
	uint8_t data[AK8963_DATA_LENGTH];
	uint8_t status;

	while (TRUE) {
		if (!pifDeviceReg_ReadRegByte(p_owner->_p_device, AK8963_REG_ST1, &status)) return FALSE;
		if (status & AK8963_DRDY_MASK) break;
		if (PIF_CHECK_ELAPSE_TIME_1MS(start_time, PIF_AK8963_MEASURE_TIMEOUT_MS)) {
			pif_error = E_TIMEOUT;
			return FALSE;
		}
	}

	if (!pifDeviceReg_ReadRegBytes(p_owner->_p_device, AK8963_REG_HXL, data, AK8963_DATA_LENGTH)) return FALSE;
	return _convert(p_owner, data, p_mag);
}

/**
 * @fn _readFuseRom
 * @brief Reads the deviation of the three axes out of the fuse ROM of the device and turns it into the
 *        multiplier of each axis, the way the datasheet gives it: (ASA - 128) / 256 + 1, which lands
 *        somewhere between 0.5 and 1.5. The fuse ROM has a mode of its own, and the device is left in power
 *        down when it is read.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE on success, FALSE on failure.
 */
static BOOL _readFuseRom(PifAk8963 *p_owner)
{
	int axis;

	if (!_writeCntl1(p_owner, AK8963_MODE_FUSE_ROM)) return FALSE;

	if (!pifDeviceReg_ReadRegBytes(p_owner->_p_device, AK8963_REG_ASAX, p_owner->_asa, AXIS_COUNT)) return FALSE;

	if (!_writeCntl1(p_owner, AK8963_MODE_POWER_DOWN)) return FALSE;

	for (axis = 0; axis < AXIS_COUNT; axis++) {
		p_owner->scale[axis] = (p_owner->_asa[axis] - 128) / 256.0f + 1.0f;
	}
	return TRUE;
}

/**
 * @fn _withinSelfTestLimit
 * @brief Tells whether a self test measurement came out where the datasheet says the field of the coil puts it.
 * @param output_bit Resolution the measurement was taken at.
 * @param p_mag Values of the 3 axes of the test.
 * @return TRUE when all three axes are within their limits, FALSE when one of them is not.
 */
static BOOL _withinSelfTestLimit(PifAk8963Bit output_bit, int16_t *p_mag)
{
	int16_t xy = output_bit == AK8963_BIT_16 ? AK8963_SELF_TEST_XY_16BIT : AK8963_SELF_TEST_XY_14BIT;
	int16_t z_min = output_bit == AK8963_BIT_16 ? AK8963_SELF_TEST_Z_MIN_16BIT : AK8963_SELF_TEST_Z_MIN_14BIT;
	int16_t z_max = output_bit == AK8963_BIT_16 ? AK8963_SELF_TEST_Z_MAX_16BIT : AK8963_SELF_TEST_Z_MAX_14BIT;

	if (p_mag[AXIS_X] < -xy || p_mag[AXIS_X] > xy) return FALSE;
	if (p_mag[AXIS_Y] < -xy || p_mag[AXIS_Y] > xy) return FALSE;
	return p_mag[AXIS_Z] >= z_min && p_mag[AXIS_Z] <= z_max;
}

/**
 * @fn _measureSelfTest
 * @brief Takes the one measurement of the self test, with the coil of the device already on.
 * @param p_owner Pointer to the owner instance.
 * @param output_bit Resolution to take it at.
 * @param p_mag Receives the values of the 3 axes.
 * @return TRUE on success, FALSE on failure.
 */
static BOOL _measureSelfTest(PifAk8963 *p_owner, PifAk8963Bit output_bit, int16_t *p_mag)
{
	if (!_writeCntl1(p_owner, (uint8_t)(AK8963_MODE_SELF_TEST | output_bit))) return FALSE;
	return _waitMeasurement(p_owner, p_mag);
}

BOOL pifAk8963_Config(PifAk8963 *p_owner, PifId id, PifImuSensor *p_imu_sensor)
{
	int axis;

	if (!p_owner || !p_imu_sensor || !p_owner->_p_device) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (id == PIF_ID_AUTO) id = pif_id++;
	p_owner->_id = id;
	for (axis = 0; axis < AXIS_COUNT; axis++) p_owner->scale[axis] = 1.0f;
	p_owner->__p_imu_sensor = p_imu_sensor;

	// Start from the reset state, so nothing an earlier run left behind is still in the registers.
	// Initialization runs before there is anything to schedule, so the wait holds the CPU and nothing is
	// lost by it.
	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, AK8963_REG_CNTL2, AK8963_SRST(1))) return FALSE;
	pif_Delay1ms(PIF_AK8963_RESET_DELAY_MS);

	if (!_readFuseRom(p_owner)) return FALSE;

	if (!pifAk8963_SetMode(p_owner, AK8963_MODE_DEFAULT, AK8963_BIT_DEFAULT)) return FALSE;

#ifndef PIF_NO_LOG
	pifLog_Printf(LT_INFO, "AK8963 scale: X=%f Y=%f Z=%f", (double)p_owner->scale[AXIS_X],
			(double)p_owner->scale[AXIS_Y], (double)p_owner->scale[AXIS_Z]);
#endif

	p_imu_sensor->_measure |= IMU_MEASURE_MAGNETO;

	p_imu_sensor->__mag_info.read = (PifImuSensorRead)pifAk8963_ReadMag;
	p_imu_sensor->__mag_info.p_context = p_owner;
	return TRUE;
}

BOOL pifAk8963_SetMode(PifAk8963 *p_owner, PifAk8963Mode mode, PifAk8963Bit output_bit)
{
	if (!_writeCntl1(p_owner, (uint8_t)(mode | output_bit))) return FALSE;
	p_owner->__p_imu_sensor->_mag_gain = _gainLsb(output_bit);
	return TRUE;
}

BOOL pifAk8963_ReadMag(PifAk8963 *p_owner, int16_t *p_mag)
{
	uint8_t data[AK8963_DATA_LENGTH];
	uint8_t status;

	if (!pifDeviceReg_ReadRegByte(p_owner->_p_device, AK8963_REG_ST1, &status)) return FALSE;
	if (!(status & AK8963_DRDY_MASK)) return FALSE;

	if (!pifDeviceReg_ReadRegBytes(p_owner->_p_device, AK8963_REG_HXL, data, AK8963_DATA_LENGTH)) return FALSE;

	return _convert(p_owner, data, p_mag);
}

BOOL pifAk8963_ReadMagAsync(PifAk8963 *p_owner, int16_t *p_mag)
{
	uint8_t *data = p_owner->__buffer;
	PifDeviceRegState state;

	switch (p_owner->_state) {
	case AK8963_STATE_IDLE:
		if (pifDeviceReg_StartReadRegBytes(p_owner->_p_device, AK8963_REG_ST1, data, 1)) {
			p_owner->_state = AK8963_STATE_READ_ST1;
		}
		break;

	case AK8963_STATE_READ_ST1:
		state = pifDeviceReg_CheckTransfer(p_owner->_p_device);
		if (state == DRS_RUN) break;

		if (state == DRS_COMPLETE && (data[0] & AK8963_DRDY_MASK) &&
				pifDeviceReg_StartReadRegBytes(p_owner->_p_device, AK8963_REG_HXL, data, AK8963_DATA_LENGTH)) {
			p_owner->_state = AK8963_STATE_READ_DATA;
		}
		else {
			p_owner->_state = AK8963_STATE_IDLE;
		}
		break;

	case AK8963_STATE_READ_DATA:
		state = pifDeviceReg_CheckTransfer(p_owner->_p_device);
		if (state == DRS_RUN) break;

		p_owner->_state = AK8963_STATE_IDLE;
		if (state != DRS_COMPLETE) break;

		return _convert(p_owner, data, p_mag);
	}
	return FALSE;
}

BOOL pifAk8963_SelfTest(PifAk8963 *p_owner, int16_t *p_mag)
{
	uint8_t cntl1 = p_owner->_cntl1;
	PifAk8963Bit output_bit = (PifAk8963Bit)(cntl1 & AK8963_BIT_MASK);
	int16_t mag[AXIS_COUNT];
	BOOL result;

	// The coil of the self test is only switched on in power down mode.
	if (!_writeCntl1(p_owner, (uint8_t)(AK8963_MODE_POWER_DOWN | output_bit))) return FALSE;
	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, AK8963_REG_ASTC, AK8963_SELF(1))) return FALSE;

	result = _measureSelfTest(p_owner, output_bit, mag);

	// The coil goes off again whatever came of the measurement, and the device goes back to what it was
	// doing before the test.
	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, AK8963_REG_ASTC, AK8963_SELF(0))) return FALSE;
	if (!_writeCntl1(p_owner, cntl1)) return FALSE;
	if (!result) return FALSE;

	if (p_mag) {
		p_mag[AXIS_X] = mag[AXIS_X];
		p_mag[AXIS_Y] = mag[AXIS_Y];
		p_mag[AXIS_Z] = mag[AXIS_Z];
	}

	if (!_withinSelfTestLimit(output_bit, mag)) {
#ifndef PIF_NO_LOG
		pifLog_Printf(LT_WARN, "AK8963 self test: X=%d Y=%d Z=%d", mag[AXIS_X], mag[AXIS_Y], mag[AXIS_Z]);
#endif
		pif_error = E_WRONG_DATA;
		return FALSE;
	}
	return TRUE;
}
