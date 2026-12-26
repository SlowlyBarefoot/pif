// SPDX-License-Identifier: BSD-3-Clause
//
// ST publishes no register map for the VL53L1X, so the register addresses of pif_vl53l1x.h, the
// configuration block below, the per mode settings and timing budget tables, and the range status
// table come from the ST VL53L1X ultra lite driver (STSW-IMG009,
// https://www.st.com/en/embedded-software/stsw-img009.html).
// Copyright (c) STMicroelectronics. BSD-3-Clause; see THIRD_PARTY_NOTICES.md.
#include "sensor/range/pif_vl53l1x.h"


// How long to leave the device before a poll that failed is tried again. A device that did not answer is
// unlikely to answer on the next period, so the task waits rather than spinning on it.
#define VL53L1X_RETRY_DELAY_US		100000UL

// Bit 0 of VL53L1X_REG_FIRMWARE_SYSTEM_STATUS, set once the firmware has booted.
#define VL53L1X_FIRMWARE_BOOTED		0x01

// Bit 4 of VL53L1X_REG_GPIO_HV_MUX_CTRL: set makes GPIO1 active low.
#define VL53L1X_GPIO_ACTIVE_LOW		0x10

// VL53L1X_REG_SYSTEM_INTERRUPT_CONFIG_GPIO: the low three bits are the window of PifVl53l1xWindow, this bit
// on its own reports every measurement, and bit 6 adds the measurements that found no target at all.
#define VL53L1X_INTERRUPT_NEW_SAMPLE	0x20
#define VL53L1X_INTERRUPT_NO_TARGET		0x40

// The region of interest is centred here when it is too wide or too tall to fit around the optical centre
// of the part: SPAD 199 is the middle of the 16 by 16 array.
#define VL53L1X_ROI_CENTRE_MIDDLE	199

// Smallest and largest region of interest the device takes, in SPADs.
#define VL53L1X_ROI_MIN				4
#define VL53L1X_ROI_MAX				16

// 1.075 as a fraction, which is the margin the device wants on the inter-measurement period.
#define VL53L1X_IM_MARGIN_NUM		43
#define VL53L1X_IM_MARGIN_DEN		40


/**
 * @brief The whole ranging configuration of the device, VL53L1X_REG_CONFIG_FIRST to
 *        VL53L1X_REG_SYSTEM_MODE_START. The device comes up with its configuration registers unset and has no
 *        defaults of its own for them, so this block is what makes it able to range at all. It leaves the
 *        device in VL53L1X_DISTANCE_MODE_LONG, stopped, reporting every measurement on GPIO1 active high.
 *        The few registers of it that a driver changes are written again by the functions below.
 *        pifVl53l1x_Init() writes it one register at a time, so that it fits through any port.
 */
static const uint8_t s_default_config[VL53L1X_REG_SYSTEM_MODE_START - VL53L1X_REG_CONFIG_FIRST + 1] =
{
	0x00,	// 0x2D	I2C pad configuration, for fast plus mode
	0x00,	// 0x2E	bit 0 set when the I2C lines are pulled up to AVDD rather than to 1.8V
	0x00,	// 0x2F	bit 0 set when GPIO1 is pulled up to AVDD rather than to 1.8V
	0x01,	// 0x30	GPIO HV mux: active high interrupt
	0x02,	// 0x31	GPIO1 status
	0x00,	// 0x32
	0x02,	// 0x33
	0x08,	// 0x34
	0x00,	// 0x35
	0x08,	// 0x36
	0x10,	// 0x37
	0x01,	// 0x38
	0x01,	// 0x39
	0x00,	// 0x3A
	0x00,	// 0x3B
	0x00,	// 0x3C
	0x00,	// 0x3D
	0xFF,	// 0x3E
	0x00,	// 0x3F
	0x0F,	// 0x40
	0x00,	// 0x41
	0x00,	// 0x42
	0x00,	// 0x43
	0x00,	// 0x44
	0x00,	// 0x45
	0x20,	// 0x46	interrupt configuration: every new measurement
	0x0B,	// 0x47
	0x00,	// 0x48
	0x00,	// 0x49
	0x02,	// 0x4A
	0x0A,	// 0x4B	phase calibration timeout, of the long distance mode
	0x21,	// 0x4C
	0x00,	// 0x4D
	0x00,	// 0x4E
	0x05,	// 0x4F
	0x00,	// 0x50
	0x00,	// 0x51
	0x00,	// 0x52
	0x00,	// 0x53
	0xC8,	// 0x54
	0x00,	// 0x55
	0x00,	// 0x56
	0x38,	// 0x57
	0xFF,	// 0x58
	0x01,	// 0x59
	0x00,	// 0x5A
	0x08,	// 0x5B
	0x00,	// 0x5C
	0x00,	// 0x5D
	0x01,	// 0x5E	range A timeout, high byte
	0xCC,	// 0x5F	range A timeout, low byte
	0x0F,	// 0x60	VCSEL period A, of the long distance mode
	0x01,	// 0x61	range B timeout, high byte
	0xF1,	// 0x62	range B timeout, low byte
	0x0D,	// 0x63	VCSEL period B, of the long distance mode
	0x01,	// 0x64	sigma threshold, high byte: 90mm in 14.2
	0x68,	// 0x65	sigma threshold, low byte
	0x00,	// 0x66	signal threshold, high byte: 1024 kcps in 9.7
	0x80,	// 0x67	signal threshold, low byte
	0x08,	// 0x68
	0xB8,	// 0x69	valid phase high, of the long distance mode
	0x00,	// 0x6A
	0x00,	// 0x6B
	0x00,	// 0x6C	inter-measurement period, byte 3
	0x00,	// 0x6D	inter-measurement period, byte 2
	0x0F,	// 0x6E	inter-measurement period, byte 1
	0x89,	// 0x6F	inter-measurement period, byte 0
	0x00,	// 0x70
	0x00,	// 0x71
	0x00,	// 0x72	high distance threshold, high byte
	0x00,	// 0x73	high distance threshold, low byte
	0x00,	// 0x74	low distance threshold, high byte
	0x00,	// 0x75	low distance threshold, low byte
	0x00,	// 0x76
	0x01,	// 0x77
	0x0F,	// 0x78	SD config WOI, of the long distance mode
	0x0D,	// 0x79
	0x0E,	// 0x7A	SD config initial phase, of the long distance mode
	0x0E,	// 0x7B
	0x00,	// 0x7C
	0x00,	// 0x7D
	0x02,	// 0x7E
	0xC7,	// 0x7F	region of interest centre
	0xFF,	// 0x80	region of interest size: the whole 16 by 16 array
	0x9B,	// 0x81
	0x00,	// 0x82
	0x00,	// 0x83
	0x00,	// 0x84
	0x01,	// 0x85
	0x00,	// 0x86	interrupt clear
	0x00	// 0x87	mode start: stopped
};

/**
 * @brief Turns the status the device reports into a PifVl53l1xRangeStatus. A code that is not in the table,
 *        and one the table gives 255 for, is a condition the device puts no meaning on.
 */
static const uint8_t s_range_status[24] =
{
	255, 255, 255, 5, 2, 4, 1, 7, 3, 0, 255, 255, 9, 13, 255, 255, 255, 255, 10, 6, 255, 255, 11, 12
};

/**
 * @brief The two timeout registers that make up a timing budget, per distance mode. The device counts the
 *        budget in macro periods, which the VCSEL period of the mode sets the length of, so the same budget
 *        is a different pair of numbers in each mode.
 */
typedef struct StPifVl53l1xBudget
{
	uint16_t budget1ms;
	uint16_t macrop_a;
	uint16_t macrop_b;
} PifVl53l1xBudget;

static const PifVl53l1xBudget s_budget_short[] =
{
	{ 15, 0x001D, 0x0027 }, { 20, 0x0051, 0x006E }, { 33, 0x00D6, 0x006E }, { 50, 0x01AE, 0x01E8 },
	{ 100, 0x02E1, 0x0388 }, { 200, 0x03E1, 0x0496 }, { 500, 0x0591, 0x05C1 }
};

static const PifVl53l1xBudget s_budget_long[] =
{
	{ 20, 0x001E, 0x0022 }, { 33, 0x0060, 0x006E }, { 50, 0x00AD, 0x00C6 }, { 100, 0x01CC, 0x01EA },
	{ 200, 0x02D9, 0x02F8 }, { 500, 0x048F, 0x04A4 }
};


/**
 * @fn _readByte
 * @brief Reads one byte from a 16 bit register address.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register address.
 * @param p_data Receives the value.
 * @return TRUE on success, otherwise FALSE.
 */
static BOOL _readByte(PifVl53l1x *p_owner, uint16_t reg, uint8_t *p_data)
{
	return pifDeviceReg_Read(p_owner->_p_device, reg, 2, p_data, 1);
}

/**
 * @fn _readWord
 * @brief Reads a 16 bit word, high byte first, from a 16 bit register address.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register address.
 * @param p_data Receives the value.
 * @return TRUE on success, otherwise FALSE.
 */
static BOOL _readWord(PifVl53l1x *p_owner, uint16_t reg, uint16_t *p_data)
{
	uint8_t data[2];

	if (!pifDeviceReg_Read(p_owner->_p_device, reg, 2, data, 2)) return FALSE;

	*p_data = ((uint16_t)data[0] << 8) | data[1];
	return TRUE;
}

/**
 * @fn _writeByte
 * @brief Writes one byte to a 16 bit register address.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register address.
 * @param data Value.
 * @return TRUE on success, otherwise FALSE.
 */
static BOOL _writeByte(PifVl53l1x *p_owner, uint16_t reg, uint8_t data)
{
	return pifDeviceReg_Write(p_owner->_p_device, reg, 2, &data, 1);
}

/**
 * @fn _writeWord
 * @brief Writes a 16 bit word, high byte first, to a 16 bit register address.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register address.
 * @param data Value.
 * @return TRUE on success, otherwise FALSE.
 */
static BOOL _writeWord(PifVl53l1x *p_owner, uint16_t reg, uint16_t data)
{
	uint8_t value[2];

	value[0] = (uint8_t)(data >> 8);
	value[1] = (uint8_t)data;
	return pifDeviceReg_Write(p_owner->_p_device, reg, 2, value, 2);
}

/**
 * @fn _writeDWord
 * @brief Writes a 32 bit word, high byte first, to a 16 bit register address.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register address.
 * @param data Value.
 * @return TRUE on success, otherwise FALSE.
 */
static BOOL _writeDWord(PifVl53l1x *p_owner, uint16_t reg, uint32_t data)
{
	uint8_t value[4];

	value[0] = (uint8_t)(data >> 24);
	value[1] = (uint8_t)(data >> 16);
	value[2] = (uint8_t)(data >> 8);
	value[3] = (uint8_t)data;
	return pifDeviceReg_Write(p_owner->_p_device, reg, 2, value, 4);
}

/**
 * @fn _toKcps
 * @brief Turns a count rate register, which the device keeps as 9.7 Mcps, into kcps. A rate that will not
 *        fit is given as the largest one that does rather than wrapped around.
 * @param data Register value.
 * @return The rate in kcps.
 */
static uint16_t _toKcps(uint16_t data)
{
	uint32_t kcps = (uint32_t)data * 8;

	return kcps > 0xFFFF ? 0xFFFF : (uint16_t)kcps;
}

/**
 * @fn _writeTimingBudget
 * @brief Writes the two timeout registers of a timing budget for the distance mode the instance is in.
 * @param p_owner Pointer to the owner instance.
 * @param budget1ms The budget in ms.
 * @return TRUE on success, FALSE with E_INVALID_PARAM when the mode does not offer that budget.
 */
static BOOL _writeTimingBudget(PifVl53l1x *p_owner, uint16_t budget1ms)
{
	const PifVl53l1xBudget *p_table;
	size_t count, i;

	if (p_owner->_distance_mode == VL53L1X_DISTANCE_MODE_SHORT) {
		p_table = s_budget_short;
		count = sizeof(s_budget_short) / sizeof(s_budget_short[0]);
	}
	else {
		p_table = s_budget_long;
		count = sizeof(s_budget_long) / sizeof(s_budget_long[0]);
	}

	for (i = 0; i < count; i++) {
		if (p_table[i].budget1ms == budget1ms) break;
	}
	if (i >= count) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!_writeWord(p_owner, VL53L1X_REG_RANGE_CONFIG_TIMEOUT_MACROP_A_HI, p_table[i].macrop_a)) return FALSE;
	if (!_writeWord(p_owner, VL53L1X_REG_RANGE_CONFIG_TIMEOUT_MACROP_B_HI, p_table[i].macrop_b)) return FALSE;

	p_owner->_timing_budget = budget1ms;
	return TRUE;
}

/**
 * @fn _waitForDataReady
 * @brief Holds the CPU until the device reports a measurement, or until the wait runs out. Only the setup
 *        uses it: nothing is scheduled yet while it runs, so nothing is lost by holding the CPU, and the
 *        device has to have measured once before it can be trusted to measure.
 * @param p_owner Pointer to the owner instance.
 * @param timeout1ms How long to wait, in ms. The device is asked once even when this is 0.
 * @return TRUE when a measurement arrived, FALSE on a failed transfer or with E_TIMEOUT when none did.
 */
static BOOL _waitForDataReady(PifVl53l1x *p_owner, uint32_t timeout1ms)
{
	uint32_t start_time = pif_cumulative_timer1ms;
	BOOL ready;

	while (TRUE) {
		if (!pifVl53l1x_CheckForDataReady(p_owner, &ready)) return FALSE;
		if (ready) return TRUE;
		if (PIF_CHECK_ELAPSE_TIME_1MS(start_time, timeout1ms)) {
			pif_error = E_TIMEOUT;
			return FALSE;
		}
	}
}

/**
 * @fn _doTask
 * @brief Polls the device for a measurement and reads out the one that is waiting.
 * @param p_task Pointer to the task instance that invokes this callback.
 * @return How long before the next run, in microseconds, or 0 for the period of the task.
 */
static uint32_t _doTask(PifTask *p_task)
{
	PifVl53l1x *p_owner = p_task->_p_context;
	BOOL ready;

	// Nothing to collect while the device is not measuring, and the status register would only report
	// the measurement that was read last over again.
	if (!p_owner->_ranging) return 0;

	if (!pifVl53l1x_CheckForDataReady(p_owner, &ready)) goto fail;
	if (!ready) return 0;

	if (!pifVl53l1x_GetResult(p_owner, NULL)) goto fail;

#ifdef COLLECT_SIGNAL_VL53L1X
	pifCollectSignal_Put(&p_owner->__cs[VL_CSF_DISTANCE_IDX], p_owner->_result.distance);
	pifCollectSignal_Put(&p_owner->__cs[VL_CSF_STATUS_IDX], p_owner->_result.range_status);
#endif

	// Cleared before the event, so that the device may start filling the result registers again while the
	// application is still working on this measurement.
	if (!pifVl53l1x_ClearInterrupt(p_owner)) goto fail;

	if (p_owner->__evt_read) (*p_owner->__evt_read)(p_owner, TRUE, &p_owner->_result);
	return 0;

fail:
	// Reported rather than dropped. Saying nothing would leave a caller that waits on the event waiting for
	// a measurement that is never coming. The measurement handed over is the one before it.
	if (p_owner->__evt_read) (*p_owner->__evt_read)(p_owner, FALSE, &p_owner->_result);
	return VL53L1X_RETRY_DELAY_US;
}

BOOL pifVl53l1x_Init(PifVl53l1x *p_owner, PifId id, PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context)
{
	PifI2cDevice *p_device;
	uint32_t start_time;
	uint16_t model_id;
	uint8_t status;
	size_t i;

	if (!p_owner || !p_i2c) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifVl53l1x));

	p_device = pifI2cPort_AddDevice(p_i2c, PIF_ID_AUTO, addr, p_context);
	if (!p_device) return FALSE;
	p_owner->_p_device = &p_device->parent;

	// The device answers on the bus before its firmware is up, and everything below would read nothing
	// but zeros until it is.
	start_time = pif_cumulative_timer1ms;
	while (TRUE) {
		if (!_readByte(p_owner, VL53L1X_REG_FIRMWARE_SYSTEM_STATUS, &status)) goto fail;
		if (status & VL53L1X_FIRMWARE_BOOTED) break;
		if (PIF_CHECK_ELAPSE_TIME_1MS(start_time, PIF_VL53L1X_BOOT_TIMEOUT_MS)) {
			pif_error = E_TIMEOUT;
			goto fail;
		}
	}

	// A bus that answers every read the same way would otherwise be set up as a sensor and then measure
	// nothing for ever.
	if (!_readWord(p_owner, VL53L1X_REG_IDENTIFICATION_MODEL_ID, &model_id)) goto fail;
	if (model_id != VL53L1X_MODEL_ID) {
		pif_error = E_WRONG_DATA;
		goto fail;
	}

	// One register at a time rather than as one block. The block is 91 bytes, which a port with a
	// shorter buffer cannot send at once, and max_transfer_size is no help here: the device of the
	// instance is made inside this call, so the application has nowhere to set it before the block
	// goes out. 91 writes of one byte are about 10ms at 400kHz and 40ms at 100kHz, once, inside a
	// setup that already waits out a whole measurement below.
	for (i = 0; i < sizeof(s_default_config); i++) {
		if (!_writeByte(p_owner, (uint16_t)(VL53L1X_REG_CONFIG_FIRST + i), s_default_config[i])) goto fail;
	}

	// What the block above leaves the device at, which the functions below change from.
	p_owner->_distance_mode = VL53L1X_DISTANCE_MODE_LONG;
	p_owner->_timing_budget = 100;
	p_owner->__interrupt_polarity = 1;
	p_owner->_window = VL53L1X_WINDOW_EVERY_SAMPLE;
	p_owner->_roi_x = VL53L1X_ROI_MAX;
	p_owner->_roi_y = VL53L1X_ROI_MAX;

	// One measurement, which is what runs the VHV and the phase calibration of the part. Until it has
	// been taken the device has no reference to measure against.
	if (!pifVl53l1x_StartRanging(p_owner)) goto fail;
	if (!_waitForDataReady(p_owner, PIF_VL53L1X_CALIBRATION_TIMEOUT_MS)) goto fail;
	if (!pifVl53l1x_ClearInterrupt(p_owner)) goto fail;
	if (!pifVl53l1x_StopRanging(p_owner)) goto fail;

	// Two bounds for the VHV, and every later run starts from the temperature the last one came to
	// rather than calibrating from nothing, which is what keeps the first measurement after a start as
	// good as the rest.
	if (!_writeByte(p_owner, VL53L1X_REG_VHV_CONFIG_TIMEOUT_MACROP_LOOP_BOUND, 0x09)) goto fail;
	if (!_writeByte(p_owner, VL53L1X_REG_VHV_CONFIG_INIT, 0x00)) goto fail;

	// The timeouts the configuration block carries are near enough to 100ms but not the pair the device
	// gives for it, so the budget is written again here and _timing_budget is then the truth.
	if (!_writeTimingBudget(p_owner, p_owner->_timing_budget)) goto fail;

	p_owner->_id = pif_GetId(id);
	return TRUE;

fail:
	pifVl53l1x_Clear(p_owner);
	return FALSE;
}

void pifVl53l1x_Clear(PifVl53l1x *p_owner)
{
#ifdef COLLECT_SIGNAL_VL53L1X
	pifVl53l1x_ResetCsFlag(p_owner, PIF_CS_INDEX_ALL, VL_CSF_ALL_BIT);
#endif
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

BOOL pifVl53l1x_SetI2cAddress(PifVl53l1x *p_owner, uint8_t addr)
{
	PifI2cDevice *p_device;

	if (!p_owner || addr > 0x7F) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// Sent to the address the device is at now; from the acknowledge of this write on it answers at the
	// new one, so the instance has to follow it there.
	if (!_writeByte(p_owner, VL53L1X_REG_I2C_SLAVE_DEVICE_ADDRESS, addr)) return FALSE;

	p_device = (PifI2cDevice *)p_owner->_p_device;
	p_device->addr = addr;
	return TRUE;
}

BOOL pifVl53l1x_StartRanging(PifVl53l1x *p_owner)
{
	if (!_writeByte(p_owner, VL53L1X_REG_SYSTEM_MODE_START, VL53L1X_MODE_START_RANGING)) return FALSE;

	p_owner->_ranging = TRUE;
	return TRUE;
}

BOOL pifVl53l1x_StopRanging(PifVl53l1x *p_owner)
{
	// Cleared whether the writes go through or not: a device that did not answer is not measuring for
	// this driver either, and the task has nothing to collect from it.
	p_owner->_ranging = FALSE;

	// The mode bits on their own do not reach the measurement that is already under way, and in the timed
	// mode the device goes straight on to the next one: 0x00 alone leaves it ranging. The abort bit is
	// what drops it, and it has to be taken back out again or the next start writes a mode the abort
	// then cancels.
	if (!_writeByte(p_owner, VL53L1X_REG_SYSTEM_MODE_START, VL53L1X_MODE_START_ABORT)) return FALSE;
	if (!_writeByte(p_owner, VL53L1X_REG_SYSTEM_MODE_START, VL53L1X_MODE_START_STOP)) return FALSE;

	// The measurement that was dropped may have left GPIO1 asserted, which the next start would read as a
	// measurement of its own before the device has taken one.
	return pifVl53l1x_ClearInterrupt(p_owner);
}

BOOL pifVl53l1x_CheckForDataReady(PifVl53l1x *p_owner, BOOL *p_ready)
{
	uint8_t status;

	if (!p_owner || !p_ready) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// The device says a measurement is ready by driving GPIO1 to its active level, and the register
	// below is that pin read back, so a platform that has not wired the pin learns it the same way.
	if (!_readByte(p_owner, VL53L1X_REG_GPIO_TIO_HV_STATUS, &status)) return FALSE;

	*p_ready = (status & 0x01) == p_owner->__interrupt_polarity;
	return TRUE;
}

BOOL pifVl53l1x_ClearInterrupt(PifVl53l1x *p_owner)
{
	return _writeByte(p_owner, VL53L1X_REG_SYSTEM_INTERRUPT_CLEAR, 0x01);
}

BOOL pifVl53l1x_GetResult(PifVl53l1x *p_owner, PifVl53l1xResult *p_result)
{
	uint8_t data[VL53L1X_RESULT_SIZE];
	uint8_t status;

	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// One transfer rather than five: the device holds the whole measurement still until the interrupt is
	// cleared, and the registers of it sit next to each other from the status on.
	if (!pifDeviceReg_Read(p_owner->_p_device, VL53L1X_REG_RESULT_RANGE_STATUS, 2, data, VL53L1X_RESULT_SIZE))
		return FALSE;

	status = data[0] & 0x1F;
	p_owner->_result.range_status = (size_t)status < sizeof(s_range_status) ? s_range_status[status] :
			VL53L1X_RANGE_STATUS_NONE;
	// The SPAD count is 8.8, and only the whole SPADs of it mean anything.
	p_owner->_result.spad_count = data[3];
	p_owner->_result.ambient_rate = _toKcps(((uint16_t)data[7] << 8) | data[8]);
	p_owner->_result.distance = ((uint16_t)data[13] << 8) | data[14];
	p_owner->_result.signal_rate = _toKcps(((uint16_t)data[15] << 8) | data[16]);

	if (p_result) *p_result = p_owner->_result;
	return TRUE;
}

BOOL pifVl53l1x_GetDistance(PifVl53l1x *p_owner, uint16_t *p_distance)
{
	if (!p_owner || !p_distance) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	return _readWord(p_owner, VL53L1X_REG_RESULT_FINAL_CROSSTALK_CORRECTED_RANGE_MM_SD0, p_distance);
}

BOOL pifVl53l1x_SetDistanceMode(PifVl53l1x *p_owner, PifVl53l1xDistanceMode mode)
{
	PifVl53l1xDistanceMode previous;

	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	switch (mode) {
	case VL53L1X_DISTANCE_MODE_SHORT:
		// A shorter VCSEL period: less light goes out, which is what keeps ambient light from drowning
		// the return, and the window the phase has to land in narrows with it.
		if (!_writeByte(p_owner, VL53L1X_REG_PHASECAL_CONFIG_TIMEOUT_MACROP, 0x14)) return FALSE;
		if (!_writeByte(p_owner, VL53L1X_REG_RANGE_CONFIG_VCSEL_PERIOD_A, 0x07)) return FALSE;
		if (!_writeByte(p_owner, VL53L1X_REG_RANGE_CONFIG_VCSEL_PERIOD_B, 0x05)) return FALSE;
		if (!_writeByte(p_owner, VL53L1X_REG_RANGE_CONFIG_VALID_PHASE_HIGH, 0x38)) return FALSE;
		if (!_writeWord(p_owner, VL53L1X_REG_SD_CONFIG_WOI_SD0, 0x0705)) return FALSE;
		if (!_writeWord(p_owner, VL53L1X_REG_SD_CONFIG_INITIAL_PHASE_SD0, 0x0606)) return FALSE;
		break;

	case VL53L1X_DISTANCE_MODE_LONG:
		if (!_writeByte(p_owner, VL53L1X_REG_PHASECAL_CONFIG_TIMEOUT_MACROP, 0x0A)) return FALSE;
		if (!_writeByte(p_owner, VL53L1X_REG_RANGE_CONFIG_VCSEL_PERIOD_A, 0x0F)) return FALSE;
		if (!_writeByte(p_owner, VL53L1X_REG_RANGE_CONFIG_VCSEL_PERIOD_B, 0x0D)) return FALSE;
		if (!_writeByte(p_owner, VL53L1X_REG_RANGE_CONFIG_VALID_PHASE_HIGH, 0xB8)) return FALSE;
		if (!_writeWord(p_owner, VL53L1X_REG_SD_CONFIG_WOI_SD0, 0x0F0D)) return FALSE;
		if (!_writeWord(p_owner, VL53L1X_REG_SD_CONFIG_INITIAL_PHASE_SD0, 0x0E0E)) return FALSE;
		break;

	default:
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	previous = p_owner->_distance_mode;
	p_owner->_distance_mode = mode;

	// The budget is counted in macro periods, which the VCSEL period above is the length of, so the same
	// budget in ms is a different pair of numbers here than it was in the other mode.
	// A budget the new mode does not offer leaves the instance in the mode it was in, since the device is
	// then measuring over a budget neither of the two agrees on.
	if (!_writeTimingBudget(p_owner, p_owner->_timing_budget)) {
		p_owner->_distance_mode = previous;
		return FALSE;
	}
	return TRUE;
}

BOOL pifVl53l1x_SetTimingBudget(PifVl53l1x *p_owner, uint16_t budget1ms)
{
	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	return _writeTimingBudget(p_owner, budget1ms);
}

BOOL pifVl53l1x_SetInterMeasurementPeriod(PifVl53l1x *p_owner, uint32_t period1ms)
{
	uint16_t clock_pll;

	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// 0 used to be taken as "let the device pace itself", and it is not: pifVl53l1x_StartRanging() puts the
	// device in its timed mode, where this register alone is what schedules the measurement after the one the
	// start asks for. Written 0, the device takes that one measurement and stops -- while still answering its
	// address and still reading back a data-ready bit that never comes true. Nothing fails, nothing is
	// logged, and the sensor is simply dead in a way that reads exactly like one that was never wired.
	// Refused here instead, so that it fails at the line that asked for it.
	if (!period1ms) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// The period is counted in clocks of the PLL, and how many of those go into a millisecond is
	// calibrated per part and left in the low ten bits of this register.
	if (!_readWord(p_owner, VL53L1X_REG_RESULT_OSC_CALIBRATE_VAL, &clock_pll)) return FALSE;
	clock_pll &= 0x03FF;

	// The device wants the period a little longer than it is asked for, or the measurement after it
	// starts before the one before has settled.
	if (!_writeDWord(p_owner, VL53L1X_REG_SYSTEM_INTERMEASUREMENT_PERIOD,
			(uint32_t)clock_pll * period1ms * VL53L1X_IM_MARGIN_NUM / VL53L1X_IM_MARGIN_DEN)) return FALSE;

	p_owner->_inter_measurement = period1ms;
	return TRUE;
}

BOOL pifVl53l1x_SetRoi(PifVl53l1x *p_owner, uint8_t x, uint8_t y)
{
	uint8_t centre;

	if (!p_owner || x < VL53L1X_ROI_MIN || x > VL53L1X_ROI_MAX || y < VL53L1X_ROI_MIN || y > VL53L1X_ROI_MAX) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!_readByte(p_owner, VL53L1X_REG_ROI_CONFIG_MODE_ROI_CENTRE_SPAD, &centre)) return FALSE;
	// A window over ten SPADs across would run off the edge of the array from the optical centre of the
	// part, so a window that big is centred on the middle of the array instead.
	if (x > 10 || y > 10) centre = VL53L1X_ROI_CENTRE_MIDDLE;
	if (!_writeByte(p_owner, VL53L1X_REG_ROI_CONFIG_USER_ROI_CENTRE_SPAD, centre)) return FALSE;

	if (!_writeByte(p_owner, VL53L1X_REG_ROI_CONFIG_USER_ROI_REQUESTED_GLOBAL_XY_SIZE,
			(uint8_t)(((y - 1) << 4) | (x - 1)))) return FALSE;

	p_owner->_roi_x = x;
	p_owner->_roi_y = y;
	return TRUE;
}

BOOL pifVl53l1x_SetRoiCenter(PifVl53l1x *p_owner, uint8_t centre)
{
	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	return _writeByte(p_owner, VL53L1X_REG_ROI_CONFIG_USER_ROI_CENTRE_SPAD, centre);
}

BOOL pifVl53l1x_SetOffset(PifVl53l1x *p_owner, int16_t offset1mm)
{
	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// The register is in quarters of a mm.
	if (!_writeWord(p_owner, VL53L1X_REG_ALGO_PART_TO_PART_RANGE_OFFSET_MM, (uint16_t)(offset1mm * 4)))
		return FALSE;
	// The two offsets of the measurement mode would be added on top of it.
	if (!_writeWord(p_owner, VL53L1X_REG_MM_CONFIG_INNER_OFFSET_MM, 0)) return FALSE;
	return _writeWord(p_owner, VL53L1X_REG_MM_CONFIG_OUTER_OFFSET_MM, 0);
}

BOOL pifVl53l1x_GetOffset(PifVl53l1x *p_owner, int16_t *p_offset1mm)
{
	uint16_t data;

	if (!p_owner || !p_offset1mm) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!_readWord(p_owner, VL53L1X_REG_ALGO_PART_TO_PART_RANGE_OFFSET_MM, &data)) return FALSE;

	// The offset is thirteen bits of quarter millimetres. Shifted up to the top of the word it takes the
	// sign of the field with it, and dividing by the eight it was shifted by and the four of a millimetre
	// brings it back down with that sign.
	*p_offset1mm = (int16_t)(uint16_t)(data << 3) / 32;
	return TRUE;
}

BOOL pifVl53l1x_SetXtalk(PifVl53l1x *p_owner, uint16_t xtalk1cps)
{
	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// The gradients are what a calibration over a plane would fill in; the correction here is the one
	// offset, so they are cleared.
	if (!_writeWord(p_owner, VL53L1X_REG_ALGO_CROSSTALK_X_PLANE_GRADIENT_KCPS, 0)) return FALSE;
	if (!_writeWord(p_owner, VL53L1X_REG_ALGO_CROSSTALK_Y_PLANE_GRADIENT_KCPS, 0)) return FALSE;

	// The register is 7.9 kcps, so counts per second go in shifted up nine and divided by a thousand.
	return _writeWord(p_owner, VL53L1X_REG_ALGO_CROSSTALK_PLANE_OFFSET_KCPS,
			(uint16_t)(((uint32_t)xtalk1cps << 9) / 1000));
}

BOOL pifVl53l1x_GetXtalk(PifVl53l1x *p_owner, uint16_t *p_xtalk1cps)
{
	uint16_t data;

	if (!p_owner || !p_xtalk1cps) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!_readWord(p_owner, VL53L1X_REG_ALGO_CROSSTALK_PLANE_OFFSET_KCPS, &data)) return FALSE;

	*p_xtalk1cps = (uint16_t)(((uint32_t)data * 1000) >> 9);
	return TRUE;
}

BOOL pifVl53l1x_SetSignalThreshold(PifVl53l1x *p_owner, uint16_t signal)
{
	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// kcps per SPAD into the 9.7 Mcps of the register.
	return _writeWord(p_owner, VL53L1X_REG_RANGE_CONFIG_MIN_COUNT_RATE_RTN_LIMIT_MCPS, signal >> 3);
}

BOOL pifVl53l1x_SetSigmaThreshold(PifVl53l1x *p_owner, uint16_t sigma1mm)
{
	// The register is 14.2 mm in sixteen bits, so a threshold over 16383mm has nowhere to go.
	if (!p_owner || sigma1mm > (0xFFFF >> 2)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	return _writeWord(p_owner, VL53L1X_REG_RANGE_CONFIG_SIGMA_THRESH, (uint16_t)(sigma1mm << 2));
}

BOOL pifVl53l1x_SetDistanceThreshold(PifVl53l1x *p_owner, PifVl53l1xWindow window, uint16_t low1mm, uint16_t high1mm)
{
	uint8_t config;

	if (!p_owner || window > VL53L1X_WINDOW_EVERY_SAMPLE) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!_readByte(p_owner, VL53L1X_REG_SYSTEM_INTERRUPT_CONFIG_GPIO, &config)) return FALSE;

	// Only the bit that adds the measurements with no target is kept: the condition itself is replaced
	// rather than left to gather the windows of every call.
	config &= VL53L1X_INTERRUPT_NO_TARGET;
	config |= window == VL53L1X_WINDOW_EVERY_SAMPLE ? VL53L1X_INTERRUPT_NEW_SAMPLE : (uint8_t)window;
	if (!_writeByte(p_owner, VL53L1X_REG_SYSTEM_INTERRUPT_CONFIG_GPIO, config)) return FALSE;

	if (window != VL53L1X_WINDOW_EVERY_SAMPLE) {
		if (!_writeWord(p_owner, VL53L1X_REG_SYSTEM_THRESH_HIGH, high1mm)) return FALSE;
		if (!_writeWord(p_owner, VL53L1X_REG_SYSTEM_THRESH_LOW, low1mm)) return FALSE;
	}

	p_owner->_window = window;
	return TRUE;
}

BOOL pifVl53l1x_SetInterruptPolarity(PifVl53l1x *p_owner, BOOL high)
{
	uint8_t config;

	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!_readByte(p_owner, VL53L1X_REG_GPIO_HV_MUX_CTRL, &config)) return FALSE;

	config = (uint8_t)((config & ~VL53L1X_GPIO_ACTIVE_LOW) | (high ? 0 : VL53L1X_GPIO_ACTIVE_LOW));
	if (!_writeByte(p_owner, VL53L1X_REG_GPIO_HV_MUX_CTRL, config)) return FALSE;

	// pifVl53l1x_CheckForDataReady() compares the pin against this, so it has to follow the device.
	p_owner->__interrupt_polarity = high ? 1 : 0;
	return TRUE;
}

BOOL pifVl53l1x_AttachTaskForReading(PifVl53l1x *p_owner, PifId id, uint16_t read_period,
	PifEvtVl53l1xRead evt_read, BOOL start, const char *name)
{
	if (!p_owner || !read_period) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_p_task = pifTaskManager_Add(id, TM_PERIOD, read_period * 1000UL, _doTask, p_owner, start);
	if (!p_owner->_p_task) return FALSE;
	p_owner->_p_task->name = name ? name : "VL53L1X";

	p_owner->__evt_read = evt_read;
	return TRUE;
}

void pifVl53l1x_sigReceiveInterrupt(PifVl53l1x *p_owner)
{
	if (!p_owner->_p_task) return;

	pifTask_SetTrigger(p_owner->_p_task, 0);
}

#ifdef COLLECT_SIGNAL_VL53L1X

BOOL pifVl53l1x_SetCsFlag(PifVl53l1x *p_owner, uint8_t index, PifVl53l1xCsFlag flag)
{
	(void)index;
	if (flag & VL_CSF_DISTANCE_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[VL_CSF_DISTANCE_IDX], "VLD", p_owner->_id, CSVT_INTEGER, 16,
				p_owner->_result.distance)) return FALSE;
	}
	if (flag & VL_CSF_STATUS_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[VL_CSF_STATUS_IDX], "VLS", p_owner->_id, CSVT_REG, 8,
				p_owner->_result.range_status)) return FALSE;
	}
	return TRUE;
}

void pifVl53l1x_ResetCsFlag(PifVl53l1x *p_owner, uint8_t index, PifVl53l1xCsFlag flag)
{
	(void)index;
	if (flag & VL_CSF_DISTANCE_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[VL_CSF_DISTANCE_IDX]);
	if (flag & VL_CSF_STATUS_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[VL_CSF_STATUS_IDX]);
}

#endif	// COLLECT_SIGNAL_VL53L1X
