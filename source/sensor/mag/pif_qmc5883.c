// SPDX-License-Identifier: BSD-3-Clause
#include "core/pif_log.h"
#include "sensor/mag/pif_qmc5883.h"


/**
 * @fn _changeGain
 * @brief Internal helper that supports change gain logic.
 * @param p_imu_sensor Pointer to imu sensor.
 * @param gain Gain configuration value.
 * @return None.
 */
static void _changeGain(PifImuSensor* p_imu_sensor, PifQmc5883Rng gain)
{
	switch (gain) {
	case QMC5883_RNG_2G:	p_imu_sensor->_mag_gain = 12000; break;
	case QMC5883_RNG_8G:	p_imu_sensor->_mag_gain = 3000; break;
	}
}

BOOL pifQmc5883_Detect(PifI2cPort *p_i2c, PifContext *p_context)
{
	PifI2cDevice *p_device = pifI2cPort_TemporaryDevice(p_i2c, QMC5883_I2C_ADDR, p_context);
	uint8_t chip_id, period;

	// A soft reset puts every register back to its default, so the checks below see a known state.
	if (!pifDeviceReg_WriteRegByte((PifDeviceReg *)p_device, QMC5883_REG_CONTROL_2, QMC5883_SOFT_RST_MASK)) return FALSE;
	pif_Delay1ms(20);

	// The chip ID register of the QMC5883L reads 0xFF. A bus with pull-ups and no device on it can
	// read the same, so a register is also written and read back: the SET/RESET period register,
	// set to 0x01 as the datasheet recommends and as pifQmc5883_Init() does anyway.
	if (!pifDeviceReg_ReadRegByte((PifDeviceReg *)p_device, QMC5883_REG_CHIP_ID, &chip_id) || chip_id != 0xFF) return FALSE;
	if (!pifDeviceReg_WriteRegByte((PifDeviceReg *)p_device, QMC5883_REG_SET_RESET_PERIOD, 0x01)) return FALSE;
	if (!pifDeviceReg_ReadRegByte((PifDeviceReg *)p_device, QMC5883_REG_SET_RESET_PERIOD, &period)) return FALSE;
	return period == 0x01;
}

BOOL pifQmc5883_Init(PifQmc5883 *p_owner, PifId id, PifI2cPort *p_i2c, PifContext *p_context, PifImuSensor *p_imu_sensor)
{
	PifI2cDevice *p_device;

	uint8_t data;

	if (!p_owner || !p_i2c || !p_imu_sensor) {
		pif_error = E_INVALID_PARAM;
    	return FALSE;
	}

	memset(p_owner, 0, sizeof(PifQmc5883));

    p_device = pifI2cPort_AddDevice(p_i2c, PIF_ID_AUTO, QMC5883_I2C_ADDR, p_context);
    if (!p_device) return FALSE;
    p_owner->_p_device = &p_device->parent;

    if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, QMC5883_REG_SET_RESET_PERIOD, 1)) goto fail;

    if (!pifDeviceReg_ReadRegBit8(p_owner->_p_device, QMC5883_REG_CONTROL_1, QMC5883_RNG_MASK, &data)) goto fail;
    _changeGain(p_imu_sensor, data);

	if (id == PIF_ID_AUTO) id = pif_id++;
    p_owner->_id = id;
	p_owner->__p_imu_sensor = p_imu_sensor;

	p_imu_sensor->_measure |= IMU_MEASURE_MAGNETO;

	p_imu_sensor->__mag_info.read = (PifImuSensorRead)pifQmc5883_ReadMag;
	p_imu_sensor->__mag_info.p_context = p_owner;
    return TRUE;

fail:
	pifQmc5883_Clear(p_owner);
	return FALSE;
}

void pifQmc5883_Clear(PifQmc5883* p_owner)
{
	if (p_owner->_p_device) {
		PifI2cDevice *p_device = (PifI2cDevice *)p_owner->_p_device;

		pifI2cPort_RemoveDevice(p_device->_p_port, p_device);
    	p_owner->_p_device = NULL;
	}
}

BOOL pifQmc5883_SetControl1(PifQmc5883* p_owner, uint8_t contorl_1)
{
    if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, QMC5883_REG_CONTROL_1, contorl_1)) return FALSE;
	_changeGain(p_owner->__p_imu_sensor, contorl_1 & QMC5883_RNG_MASK);
    return TRUE;
}

BOOL pifQmc5883_ReadMag(PifQmc5883* p_owner, int16_t* p_mag)
{
	uint8_t status;
	uint8_t data[6];

	if (!pifDeviceReg_ReadRegByte(p_owner->_p_device, QMC5883_REG_STATUS, &status)) return FALSE;
	if (!(status & QMC5883_DRDY_MASK)) return FALSE;

	if (!pifDeviceReg_ReadRegBytes(p_owner->_p_device, QMC5883_REG_OUT_X_LSB, data, 6)) return FALSE;

	p_mag[AXIS_X] = (int16_t)((data[1] << 8) + data[0]);
	p_mag[AXIS_Y] = (int16_t)((data[3] << 8) + data[2]);
	p_mag[AXIS_Z] = (int16_t)((data[5] << 8) + data[4]);
	return TRUE;
}

BOOL pifQmc5883_ReadMagAsync(PifQmc5883* p_owner, int16_t* p_mag)
{
	uint8_t* data = p_owner->__buffer;
	PifDeviceRegState state;

	switch (p_owner->_state) {
	case QMC5883_STATE_IDLE:
		if (pifDeviceReg_StartReadRegBytes(p_owner->_p_device, QMC5883_REG_STATUS, data, 1)) {
			p_owner->_state = QMC5883_STATE_READ_STATUS;
		}
		break;

	case QMC5883_STATE_READ_STATUS:
		state = pifDeviceReg_CheckTransfer(p_owner->_p_device);
		if (state == DRS_RUN) break;

		if (state == DRS_COMPLETE && (data[0] & QMC5883_DRDY_MASK) &&
				pifDeviceReg_StartReadRegBytes(p_owner->_p_device, QMC5883_REG_OUT_X_LSB, data, 6)) {
			p_owner->_state = QMC5883_STATE_READ_DATA;
		}
		else {
			p_owner->_state = QMC5883_STATE_IDLE;
		}
		break;

	case QMC5883_STATE_READ_DATA:
		state = pifDeviceReg_CheckTransfer(p_owner->_p_device);
		if (state == DRS_RUN) break;

		p_owner->_state = QMC5883_STATE_IDLE;
		if (state != DRS_COMPLETE) break;

		p_mag[AXIS_X] = (int16_t)((data[1] << 8) + data[0]);
		p_mag[AXIS_Y] = (int16_t)((data[3] << 8) + data[2]);
		p_mag[AXIS_Z] = (int16_t)((data[5] << 8) + data[4]);
		return TRUE;
	}
	return FALSE;
}
