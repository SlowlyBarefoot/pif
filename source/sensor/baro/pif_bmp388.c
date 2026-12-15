// SPDX-License-Identifier: BSD-3-Clause
#include "sensor/baro/pif_bmp388.h"


// How long to leave the device before asking again: after a transfer that failed, and between the
// reads of the status register while the measurement is still running.
#define BMP388_POLL_DELAY_US		1000UL
/// Shorter than any loop that would be reading a gyro in the background on this bus, so the retry lands at a
/// different point of its period rather than inside the same transfer again.
#define BMP388_BUSY_RETRY_US		200UL

// Asked for as soon as the ring comes round again, which is what a step that needs no wait of its
// own wants. It is a period rather than pifTask_SetTrigger(), because a trigger is taken before
// the pause flag and before the check that the run fits in the time left before a TM_REALTIME
// release, and stepping a reading along is ordinary work that should be subject to both.
#define BMP388_NEXT_STEP_US			1UL

// The measurement time of the datasheet (section 3.9.2), in us: a base latency, and for each of the two
// measurements a settling time and one conversion per oversampled sample.
#define BMP388_BASE_LATENCY_US		234UL
#define BMP388_SETTLE_PRESS_US		392UL
#define BMP388_SETTLE_TEMP_US		313UL
#define BMP388_CONV_TIME_US			2000UL

// Both measurements on, which is what the compensation of the pressure needs anyway: it runs on the
// compensated temperature.
#define BMP388_PWR_CTRL_BOTH		(BMP388_PC_PRESS_EN(1) | BMP388_PC_TEMP_EN(1))


/**
 * @fn _readRegs
 * @brief Reads registers, leaving out the dummy byte the chip sends first on every SPI read.
 * @param p_owner Pointer to the owner instance.
 * @param reg First register to read.
 * @param p_data Buffer that receives the data.
 * @param size Number of bytes to read, at most BMP388_CALIB_LENGTH.
 * @return TRUE on success, FALSE on failure.
 */
static BOOL _readRegs(PifBmp388 *p_owner, uint8_t reg, uint8_t *p_data, uint8_t size)
{
	uint8_t buffer[BMP388_CALIB_LENGTH + 1];
	uint8_t i;

	if (!p_owner->__dummy_read) return pifDeviceReg_ReadRegBytes(p_owner->_p_device, reg, p_data, size);

	if (size >= sizeof(buffer)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!pifDeviceReg_ReadRegBytes(p_owner->_p_device, reg, buffer, (uint16_t)(size + 1))) return FALSE;
	for (i = 0; i < size; i++) p_data[i] = buffer[i + 1];
	return TRUE;
}

/**
 * @fn _parseCalib
 * @brief Turns the 21 bytes of the trimming into the floating point coefficients of the datasheet
 *        (section 8.4). Each one is the raw value divided by a power of two, so the compensation below is
 *        plain arithmetic.
 * @param p_owner Pointer to the owner instance.
 * @param p_data The 21 bytes of CALIB_DATA.
 */
static void _parseCalib(PifBmp388 *p_owner, const uint8_t *p_data)
{
	PifBmp388CalibParam *p_calib = &p_owner->__calib_param;
	uint16_t nvm_t1, nvm_t2, nvm_p5, nvm_p6;
	int16_t nvm_p1, nvm_p2, nvm_p9;
	int8_t nvm_t3, nvm_p3, nvm_p4, nvm_p7, nvm_p8, nvm_p10, nvm_p11;

	// The registers are little endian, and signed where the datasheet says so. They are picked out byte by
	// byte rather than cast over, which no alignment or padding of the target has a say in.
	nvm_t1 = (uint16_t)(p_data[0] | (p_data[1] << 8));
	nvm_t2 = (uint16_t)(p_data[2] | (p_data[3] << 8));
	nvm_t3 = (int8_t)p_data[4];
	nvm_p1 = (int16_t)(p_data[5] | (p_data[6] << 8));
	nvm_p2 = (int16_t)(p_data[7] | (p_data[8] << 8));
	nvm_p3 = (int8_t)p_data[9];
	nvm_p4 = (int8_t)p_data[10];
	nvm_p5 = (uint16_t)(p_data[11] | (p_data[12] << 8));
	nvm_p6 = (uint16_t)(p_data[13] | (p_data[14] << 8));
	nvm_p7 = (int8_t)p_data[15];
	nvm_p8 = (int8_t)p_data[16];
	nvm_p9 = (int16_t)(p_data[17] | (p_data[18] << 8));
	nvm_p10 = (int8_t)p_data[19];
	nvm_p11 = (int8_t)p_data[20];

	p_calib->par_t1 = (float)nvm_t1 / 0.00390625f;			// 2^-8
	p_calib->par_t2 = (float)nvm_t2 / 1073741824.0f;		// 2^30
	p_calib->par_t3 = (float)nvm_t3 / 281474976710656.0f;	// 2^48
	p_calib->par_p1 = ((float)nvm_p1 - 16384.0f) / 1048576.0f;		// 2^20
	p_calib->par_p2 = ((float)nvm_p2 - 16384.0f) / 536870912.0f;	// 2^29
	p_calib->par_p3 = (float)nvm_p3 / 4294967296.0f;		// 2^32
	p_calib->par_p4 = (float)nvm_p4 / 137438953472.0f;		// 2^37
	p_calib->par_p5 = (float)nvm_p5 / 0.125f;				// 2^-3
	p_calib->par_p6 = (float)nvm_p6 / 64.0f;				// 2^6
	p_calib->par_p7 = (float)nvm_p7 / 256.0f;				// 2^8
	p_calib->par_p8 = (float)nvm_p8 / 32768.0f;				// 2^15
	p_calib->par_p9 = (float)nvm_p9 / 281474976710656.0f;	// 2^48
	p_calib->par_p10 = (float)nvm_p10 / 281474976710656.0f;	// 2^48
	p_calib->par_p11 = (float)nvm_p11 / 36893488147419103232.0f;	// 2^65
}

// Floating point compensation from the BMP388 datasheet (section 9.3). The temperature comes out in
// DegC and is kept as t_lin, which _compensate_P() runs on.
/**
 * @fn _compensate_T
 * @brief Internal helper that supports compensate t logic.
 * @param p_owner Pointer to the owner instance.
 * @param uncomp_T Raw ADC temperature sample.
 * @return Temperature in degrees C.
 */
static float _compensate_T(PifBmp388 *p_owner, int32_t uncomp_T)
{
	PifBmp388CalibParam *p_calib = &p_owner->__calib_param;
	float partial_data1, partial_data2;

	partial_data1 = (float)uncomp_T - p_calib->par_t1;
	partial_data2 = partial_data1 * p_calib->par_t2;
	p_calib->t_lin = partial_data2 + (partial_data1 * partial_data1) * p_calib->par_t3;
	return p_calib->t_lin;
}

/**
 * @fn _compensate_P
 * @brief Internal helper that supports compensate p logic.
 * @param p_owner Pointer to the owner instance.
 * @param uncomp_P Raw ADC pressure sample.
 * @return Pressure in hPa.
 */
static float _compensate_P(PifBmp388 *p_owner, int32_t uncomp_P)
{
	PifBmp388CalibParam *p_calib = &p_owner->__calib_param;
	float partial_data1, partial_data2, partial_data3, partial_data4;
	float partial_out1, partial_out2;
	float t_lin = p_calib->t_lin;
	float press = (float)uncomp_P;

	partial_data1 = p_calib->par_p6 * t_lin;
	partial_data2 = p_calib->par_p7 * (t_lin * t_lin);
	partial_data3 = p_calib->par_p8 * (t_lin * t_lin * t_lin);
	partial_out1 = p_calib->par_p5 + partial_data1 + partial_data2 + partial_data3;

	partial_data1 = p_calib->par_p2 * t_lin;
	partial_data2 = p_calib->par_p3 * (t_lin * t_lin);
	partial_data3 = p_calib->par_p4 * (t_lin * t_lin * t_lin);
	partial_out2 = press * (p_calib->par_p1 + partial_data1 + partial_data2 + partial_data3);

	partial_data1 = press * press;
	partial_data2 = p_calib->par_p9 + p_calib->par_p10 * t_lin;
	partial_data3 = partial_data1 * partial_data2;
	partial_data4 = partial_data3 + (press * press * press) * p_calib->par_p11;

	// The datasheet gives Pa, and every barometer of pif hands over hPa.
	return (partial_out1 + partial_out2 + partial_data4) / 100.0f;
}

/**
 * @fn _doTask
 * @brief Internal helper that supports do task logic.
 * @param p_task Pointer to the task instance that invokes this callback.
 * @return Computed integer value.
 */
static uint32_t _doTask(PifTask *p_task)
{
	PifBmp388 *p_owner = p_task->_p_context;
	uint8_t data[6];
	uint32_t delay = BMP388_POLL_DELAY_US;
	uint16_t gap;
	float pressure;
	float temperature;

	// Another device of this bus is reading in the background. Waiting for it costs this reading a little of
	// its period; taking the refusal as a failed read would cost it the whole one and log an error for it.
	if (!pifDeviceReg_CanTransfer(p_owner->_p_device)) return BMP388_BUSY_RETRY_US;

	switch (p_owner->__state) {
	case BMP388_STATE_START:
		// The read period counts from here, so a start that has to be retried below does not move
		// the grid along with it.
		p_owner->__start_time = pif_cumulative_timer1ms;
		p_owner->__state = BMP388_STATE_TRIGGER;
		// fall through

	case BMP388_STATE_TRIGGER:
		if (pifBmp388_StartMeasurement(p_owner)) {
			delay = p_owner->__delay * 1000UL;
			p_owner->__state = BMP388_STATE_WAIT;
		}
		break;

	case BMP388_STATE_WAIT:
		if (_readRegs(p_owner, BMP388_REG_STATUS, data, 1)) {
			if ((data[0] & (BMP388_S_DRDY_PRESS_MASK | BMP388_S_DRDY_TEMP_MASK)) ==
					(BMP388_S_DRDY_PRESS_MASK | BMP388_S_DRDY_TEMP_MASK)) {
				// Nothing more has to be left for: the sample is sitting in the device.
				p_owner->__state = BMP388_STATE_READ;
				delay = BMP388_NEXT_STEP_US;
			}
		}
		break;

	case BMP388_STATE_READ:
		if (_readRegs(p_owner, BMP388_REG_DATA_0, data, 6)) {
			p_owner->__raw_pressure = (int32_t)((uint32_t)data[0] | ((uint32_t)data[1] << 8) |
					((uint32_t)data[2] << 16));
			p_owner->__raw_temperature = (int32_t)((uint32_t)data[3] | ((uint32_t)data[4] << 8) |
					((uint32_t)data[5] << 16));
			p_owner->__state = BMP388_STATE_CALCURATE;
			delay = BMP388_NEXT_STEP_US;
		}
		break;

	case BMP388_STATE_CALCURATE:
		temperature = _compensate_T(p_owner, p_owner->__raw_temperature);
		pressure = _compensate_P(p_owner, p_owner->__raw_pressure);

		if (p_owner->__evt_read) (*p_owner->__evt_read)(pressure, temperature);

		// What is left of the read period, so that the readings keep to their grid however long the
		// measurement took. A reading that already overran it starts the next one straight away.
		gap = pif_cumulative_timer1ms - p_owner->__start_time;
		if (gap < p_owner->__read_period) {
			delay = (p_owner->__read_period - gap) * 1000UL;
		}
		else {
			delay = BMP388_NEXT_STEP_US;
		}
		p_owner->__state = BMP388_STATE_START;
		break;

	default:
		break;
	}
	return delay;
}

BOOL pifBmp388_IsChipId(uint8_t chip_id)
{
	return chip_id == BMP388_WHO_AM_I_CONST || chip_id == BMP390_WHO_AM_I_CONST;
}

BOOL pifBmp388_Config(PifBmp388 *p_owner, PifId id)
{
	uint8_t data[BMP388_CALIB_LENGTH];

	if (!p_owner || !p_owner->_p_device) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// The wait here holds the CPU on purpose: this runs once at start-up. The reset puts the trimming
	// registers back as well, so it comes before they are read.
	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, BMP388_REG_CMD, BMP388_CMD_SOFT_RESET)) return FALSE;
	pif_Delay1ms(PIF_BMP388_RESET_DELAY_MS);

	if (!_readRegs(p_owner, BMP388_REG_CHIP_ID, data, 1)) return FALSE;
	if (!pifBmp388_IsChipId(data[0])) {
		pif_error = E_WRONG_DATA;
		return FALSE;
	}
	p_owner->_chip_id = data[0];

	if (id == PIF_ID_AUTO) id = pif_id++;
	p_owner->_id = id;

	if (!_readRegs(p_owner, BMP388_REG_CALIB_DATA, data, BMP388_CALIB_LENGTH)) return FALSE;
	_parseCalib(p_owner, data);

	// Both measurements on and the chip asleep: every reading is a forced measurement of its own, which is
	// what lets the period be the task's business rather than the ODR register's.
	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, BMP388_REG_PWR_CTRL,
			BMP388_PWR_CTRL_BOTH | BMP388_MODE_SLEEP)) return FALSE;

	// Pressure 8 times oversampled and temperature once, which is the "standard resolution" the datasheet
	// pairs for a barometer, until pifBmp388_SetOverSamplingRate() says otherwise.
	if (!pifBmp388_SetOverSamplingRate(p_owner, BMP388_OSR_P_X8, BMP388_OSR_T_X1)) return FALSE;

	return pifBmp388_SetFilter(p_owner, BMP388_FILTER_X3);
}

BOOL pifBmp388_SetOverSamplingRate(PifBmp388 *p_owner, uint8_t osr_p, uint8_t osr_t)
{
	uint32_t us;

	if (!p_owner || (osr_p & ~BMP388_OSR_P_MASK) || (osr_t & ~BMP388_OSR_T_MASK)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!pifDeviceReg_WriteRegByte(p_owner->_p_device, BMP388_REG_OSR, (uint8_t)(osr_p | osr_t))) return FALSE;

	p_owner->_osr_p = osr_p;
	p_owner->_osr_t = osr_t;

	us = BMP388_BASE_LATENCY_US;
	us += BMP388_SETTLE_PRESS_US + (BMP388_CONV_TIME_US << osr_p);
	us += BMP388_SETTLE_TEMP_US + (BMP388_CONV_TIME_US << (osr_t >> 3));
	p_owner->__delay = (uint16_t)((us + 999) / 1000);
	return TRUE;
}

BOOL pifBmp388_SetFilter(PifBmp388 *p_owner, PifBmp388Filter filter)
{
	if (!p_owner || ((uint8_t)filter & ~BMP388_FILTER_MASK)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	return pifDeviceReg_WriteRegByte(p_owner->_p_device, BMP388_REG_CONFIG, (uint8_t)filter);
}

BOOL pifBmp388_StartMeasurement(PifBmp388 *p_owner)
{
	return pifDeviceReg_WriteRegByte(p_owner->_p_device, BMP388_REG_PWR_CTRL,
			BMP388_PWR_CTRL_BOTH | BMP388_MODE_FORCED);
}

BOOL pifBmp388_ReadRawData(PifBmp388 *p_owner, int32_t *p_pressure, int32_t *p_temperature)
{
	uint8_t data[6];

	// Nothing is waited for. The device says whether the measurement has finished, so a caller that
	// finds it has not comes back on its next release instead of holding the CPU until it does.
	if (!_readRegs(p_owner, BMP388_REG_STATUS, data, 1)) return FALSE;
	if ((data[0] & (BMP388_S_DRDY_PRESS_MASK | BMP388_S_DRDY_TEMP_MASK)) !=
			(BMP388_S_DRDY_PRESS_MASK | BMP388_S_DRDY_TEMP_MASK)) return FALSE;

	if (!_readRegs(p_owner, BMP388_REG_DATA_0, data, 6)) return FALSE;

	*p_pressure = (int32_t)((uint32_t)data[0] | ((uint32_t)data[1] << 8) | ((uint32_t)data[2] << 16));
	*p_temperature = (int32_t)((uint32_t)data[3] | ((uint32_t)data[4] << 8) | ((uint32_t)data[5] << 16));
	return TRUE;
}

BOOL pifBmp388_ReadBarometric(PifBmp388 *p_owner, float *p_pressure, float *p_temperature)
{
	int32_t pressure, temperature;
	float value;

	if (!pifBmp388_ReadRawData(p_owner, &pressure, &temperature)) return FALSE;

	// The temperature is compensated even when it is not asked for: that is what updates the t_lin the
	// pressure compensation depends on.
	value = _compensate_T(p_owner, temperature);
	if (p_temperature) *p_temperature = value;
	if (p_pressure) *p_pressure = _compensate_P(p_owner, pressure);
	return TRUE;
}

BOOL pifBmp388_AttachTaskForReading(PifBmp388 *p_owner, PifId id, uint16_t read_period,
		PifEvtBaroRead evt_read, BOOL start, const char *name)
{
	p_owner->_p_task = pifTaskManager_Add(id, TM_PERIOD, read_period * 1000UL, _doTask, p_owner, start);
	if (!p_owner->_p_task) return FALSE;
	p_owner->_p_task->name = name ? name : "BMP388";

	p_owner->__read_period = read_period;
	p_owner->__evt_read = evt_read;
	p_owner->__state = BMP388_STATE_START;
	return TRUE;
}
