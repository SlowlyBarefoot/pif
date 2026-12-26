// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_vl53l1x.h
 * @brief ST VL53L1X time-of-flight laser ranging sensor on I2C.
 *
 * The device measures the time a pulse of 940nm light takes to come back from a target and gives the
 * distance in mm, up to about 4m. It is driven through 16 bit register addresses, and the whole of its
 * ranging configuration sits in the block from VL53L1X_REG_CONFIG_FIRST to VL53L1X_REG_SYSTEM_MODE_START that
 * pifVl53l1x_Init() writes.
 *
 * A measurement is asked for with pifVl53l1x_StartRanging() and the device repeats it on its own until
 * pifVl53l1x_StopRanging(). Each one takes the timing budget set with pifVl53l1x_SetTimingBudget(), and the
 * device says it is over through its GPIO1 pin and through VL53L1X_REG_GPIO_TIO_HV_STATUS, which
 * pifVl53l1x_CheckForDataReady() reads. The result then has to be taken with pifVl53l1x_GetResult() and the
 * interrupt cleared with pifVl53l1x_ClearInterrupt() before the next one arrives.
 *
 * pifVl53l1x_AttachTaskForReading() does all of that in a task: it polls the device, reads each measurement
 * out and hands it to the read event. A platform that has GPIO1 wired to a pin can call
 * pifVl53l1x_sigReceiveInterrupt() from the edge interrupt, which brings that task forward instead of leaving
 * it to its next period.
 */
#ifndef PIF_VL53L1X_H
#define PIF_VL53L1X_H


#include "communication/pif_i2c.h"
#include "core/pif_task_manager.h"
#if defined(PIF_COLLECT_SIGNAL) && defined(PIF_COLLECT_SIGNAL_VL53L1X)
	#define COLLECT_SIGNAL_VL53L1X	///< Defined when PIF_COLLECT_SIGNAL is on and PIF_COLLECT_SIGNAL_VL53L1X is too
	#include "monitor/pif_collect_signal.h"
#endif


#define VL53L1X_I2C_ADDR			0x29	///< Address the device answers at until pifVl53l1x_SetI2cAddress() moves it

#define VL53L1X_MODEL_ID			0xEACC	///< What VL53L1X_REG_IDENTIFICATION_MODEL_ID reads on a VL53L1X

/// How long pifVl53l1x_Init() waits for the firmware of the device to boot, which the datasheet gives as
/// 1.2ms after the supply is up. 0 for a platform that waits for the device elsewhere: the state is then
/// read once and the setup gives up if it is not booted yet.
#ifndef PIF_VL53L1X_BOOT_TIMEOUT_MS
#define PIF_VL53L1X_BOOT_TIMEOUT_MS		50
#endif

/// How long pifVl53l1x_Init() waits for the one measurement it takes to calibrate the device, which runs with
/// the timing budget the configuration block carries, about 100ms. 0 as above.
#ifndef PIF_VL53L1X_CALIBRATION_TIMEOUT_MS
#define PIF_VL53L1X_CALIBRATION_TIMEOUT_MS	500
#endif


/**
 * @brief Registers of the device, at 16 bit addresses. Only the ones a driver needs are named.
 */
typedef enum EnPifVl53l1xReg
{
	VL53L1X_REG_SOFT_RESET						= 0x0000,	///< 0 holds the device in reset, 1 lets it boot
	VL53L1X_REG_I2C_SLAVE_DEVICE_ADDRESS		= 0x0001,	///< 7 bit address the device answers at
	VL53L1X_REG_VHV_CONFIG_TIMEOUT_MACROP_LOOP_BOUND	= 0x0008,	///< Bounds of the VHV loop
	VL53L1X_REG_VHV_CONFIG_INIT					= 0x000B,	///< 0 starts VHV from the temperature of the last run
	VL53L1X_REG_ALGO_CROSSTALK_PLANE_OFFSET_KCPS	= 0x0016,	///< Crosstalk of the cover glass, 7.9 kcps
	VL53L1X_REG_ALGO_CROSSTALK_X_PLANE_GRADIENT_KCPS	= 0x0018,
	VL53L1X_REG_ALGO_CROSSTALK_Y_PLANE_GRADIENT_KCPS	= 0x001A,
	VL53L1X_REG_ALGO_PART_TO_PART_RANGE_OFFSET_MM	= 0x001E,	///< Offset of the part, in quarters of a mm
	VL53L1X_REG_MM_CONFIG_INNER_OFFSET_MM		= 0x0020,
	VL53L1X_REG_MM_CONFIG_OUTER_OFFSET_MM		= 0x0022,
	VL53L1X_REG_CONFIG_FIRST					= 0x002D,	///< First register of the configuration block
	VL53L1X_REG_GPIO_HV_MUX_CTRL				= 0x0030,	///< Bit 4 is 0 for an active high GPIO1
	VL53L1X_REG_GPIO_TIO_HV_STATUS				= 0x0031,	///< Bit 0 is the level GPIO1 is at
	VL53L1X_REG_SYSTEM_INTERRUPT_CONFIG_GPIO	= 0x0046,	///< What GPIO1 reports: a window, or every measurement
	VL53L1X_REG_PHASECAL_CONFIG_TIMEOUT_MACROP	= 0x004B,
	VL53L1X_REG_RANGE_CONFIG_TIMEOUT_MACROP_A_HI	= 0x005E,	///< Timeout of range A, which with B is the timing budget
	VL53L1X_REG_RANGE_CONFIG_VCSEL_PERIOD_A		= 0x0060,
	VL53L1X_REG_RANGE_CONFIG_TIMEOUT_MACROP_B_HI	= 0x0061,
	VL53L1X_REG_RANGE_CONFIG_VCSEL_PERIOD_B		= 0x0063,
	VL53L1X_REG_RANGE_CONFIG_SIGMA_THRESH		= 0x0064,	///< Sigma threshold, 14.2 mm
	VL53L1X_REG_RANGE_CONFIG_MIN_COUNT_RATE_RTN_LIMIT_MCPS	= 0x0066,	///< Signal threshold, 9.7 Mcps
	VL53L1X_REG_RANGE_CONFIG_VALID_PHASE_HIGH	= 0x0069,
	VL53L1X_REG_SYSTEM_INTERMEASUREMENT_PERIOD	= 0x006C,	///< Period of the repeated measurements, in PLL clocks
	VL53L1X_REG_SYSTEM_THRESH_HIGH				= 0x0072,	///< High distance threshold in mm
	VL53L1X_REG_SYSTEM_THRESH_LOW				= 0x0074,	///< Low distance threshold in mm
	VL53L1X_REG_SD_CONFIG_WOI_SD0				= 0x0078,
	VL53L1X_REG_SD_CONFIG_INITIAL_PHASE_SD0		= 0x007A,
	VL53L1X_REG_ROI_CONFIG_USER_ROI_CENTRE_SPAD	= 0x007F,	///< SPAD the region of interest is centred on
	VL53L1X_REG_ROI_CONFIG_USER_ROI_REQUESTED_GLOBAL_XY_SIZE	= 0x0080,	///< Height in the high nibble, width in the low one
	VL53L1X_REG_SYSTEM_INTERRUPT_CLEAR			= 0x0086,	///< 1 clears the interrupt and frees the result registers
	VL53L1X_REG_SYSTEM_MODE_START				= 0x0087,	///< 0x40 starts the measurements, 0x00 stops them
	VL53L1X_REG_RESULT_RANGE_STATUS				= 0x0089,	///< First of the 17 result bytes pifVl53l1x_GetResult() reads
	VL53L1X_REG_RESULT_DSS_ACTUAL_EFFECTIVE_SPADS_SD0	= 0x008C,	///< SPADs the measurement used, 8.8
	VL53L1X_REG_RESULT_AMBIENT_COUNT_RATE_MCPS_SD	= 0x0090,	///< Ambient light, 9.7 Mcps
	VL53L1X_REG_RESULT_FINAL_CROSSTALK_CORRECTED_RANGE_MM_SD0	= 0x0096,	///< Distance in mm
	VL53L1X_REG_RESULT_PEAK_SIGNAL_COUNT_RATE_CROSSTALK_CORRECTED_MCPS_SD0	= 0x0098,	///< Return signal, 9.7 Mcps
	VL53L1X_REG_RESULT_OSC_CALIBRATE_VAL		= 0x00DE,	///< PLL clocks in a millisecond, in its low 10 bits
	VL53L1X_REG_FIRMWARE_SYSTEM_STATUS			= 0x00E5,	///< Bit 0 is set once the firmware has booted
	VL53L1X_REG_IDENTIFICATION_MODEL_ID			= 0x010F,	///< VL53L1X_MODEL_ID
	VL53L1X_REG_ROI_CONFIG_MODE_ROI_CENTRE_SPAD	= 0x013E	///< SPAD the optical centre of the part is at
} PifVl53l1xReg;

#define VL53L1X_MODE_START_RANGING	0x40	///< Written to VL53L1X_REG_SYSTEM_MODE_START to measure back to back
#define VL53L1X_MODE_START_ABORT	0x80	///< Written there to drop the measurement under way
#define VL53L1X_MODE_START_STOP		0x00	///< Written there to leave no mode running

#define VL53L1X_RESULT_SIZE			17	///< Result bytes from VL53L1X_REG_RESULT_RANGE_STATUS on

/**
 * @brief Range the device is set up for. The two differ in the VCSEL period, which trades reach against
 *        immunity to ambient light.
 */
typedef enum EnPifVl53l1xDistanceMode
{
	VL53L1X_DISTANCE_MODE_SHORT		= 1,	///< Up to about 1.3m, and the better of the two in bright light
	VL53L1X_DISTANCE_MODE_LONG		= 2	///< Up to about 4m. What pifVl53l1x_Init() leaves the device in.
} PifVl53l1xDistanceMode;

/**
 * @brief What the device made of a measurement, as PifVl53l1xResult.range_status.
 *
 * The device reports its own status codes, which are translated into these. A code it gives no meaning for
 * comes out as VL53L1X_RANGE_STATUS_NONE, and a few of its internal conditions come out as numbers of their
 * own that are not named here. Only VL53L1X_RANGE_STATUS_VALID means the distance can be used.
 */
typedef enum EnPifVl53l1xRangeStatus
{
	VL53L1X_RANGE_STATUS_VALID			= 0,	///< The distance is good
	VL53L1X_RANGE_STATUS_SIGMA_FAIL		= 1,	///< The spread of the measurement is over the sigma threshold
	VL53L1X_RANGE_STATUS_SIGNAL_FAIL	= 2,	///< The return signal is under the signal threshold
	VL53L1X_RANGE_STATUS_MIN_RANGE_FAIL	= 3,	///< The target is nearer than the device can measure
	VL53L1X_RANGE_STATUS_OUT_OF_BOUNDS	= 4,	///< The phase of the return is outside the window that is valid
	VL53L1X_RANGE_STATUS_HARDWARE_FAIL	= 5,	///< The device reported a hardware or VCSEL fault
	VL53L1X_RANGE_STATUS_WRAPAROUND		= 7,	///< A target beyond the reach folded back into the window
	VL53L1X_RANGE_STATUS_NONE			= 255	///< No measurement, or a status with no meaning of its own
} PifVl53l1xRangeStatus;

/**
 * @brief Which distances make GPIO1 report a measurement, for pifVl53l1x_SetDistanceThreshold().
 */
typedef enum EnPifVl53l1xWindow
{
	VL53L1X_WINDOW_BELOW_LOW		= 0,	///< Below the low threshold
	VL53L1X_WINDOW_ABOVE_HIGH		= 1,	///< Above the high threshold
	VL53L1X_WINDOW_OUT_OF_WINDOW	= 2,	///< Outside the two thresholds
	VL53L1X_WINDOW_IN_WINDOW		= 3,	///< Between the two thresholds
	VL53L1X_WINDOW_EVERY_SAMPLE		= 4	///< Every measurement, whatever it came to. The default.
} PifVl53l1xWindow;

#ifdef COLLECT_SIGNAL_VL53L1X

/**
 * @brief Signals of a VL53L1X for pifVl53l1x_SetCsFlag() and pifVl53l1x_ResetCsFlag().
 *
 * The _IDX values index the signals, the _BIT values select them.
 */
typedef enum EnPifVl53l1xCsFlag
{
	VL_CSF_OFF				= 0,

	VL_CSF_DISTANCE_IDX		= 0,	///< Distance of the measurement in mm
	VL_CSF_STATUS_IDX		= 1,	///< PifVl53l1xRangeStatus of the measurement

	VL_CSF_DISTANCE_BIT		= 1,
	VL_CSF_STATUS_BIT		= 2,
	VL_CSF_ALL_BIT			= 3,

	VL_CSF_COUNT			= 2
} PifVl53l1xCsFlag;

#endif	// COLLECT_SIGNAL_VL53L1X


/**
 * @class StPifVl53l1xResult
 * @brief One measurement, as pifVl53l1x_GetResult() reads it out of the device.
 */
typedef struct StPifVl53l1xResult
{
	uint16_t distance;	///< Distance to the target in mm, crosstalk corrected. Only good with a valid status.
	uint16_t signal_rate;	///< Return signal of the target, in kcps per SPAD
	uint16_t ambient_rate;	///< Ambient light the measurement had to work against, in kcps per SPAD
	uint16_t spad_count;	///< SPADs the measurement used
	/// One of PifVl53l1xRangeStatus, or another code of the device for a condition it names nothing for.
	/// Only VL53L1X_RANGE_STATUS_VALID means the distance can be used.
	uint8_t range_status;
} PifVl53l1xResult;

struct StPifVl53l1x;
typedef struct StPifVl53l1x PifVl53l1x;

/**
 * @brief Reports a measurement the reading task took.
 * @param p_owner Pointer to the owner instance.
 * @param result TRUE when the measurement was read; FALSE when one of its transfers failed, in which case
 *        p_result carries the measurement before it rather than a new one.
 * @param p_result The measurement, also left in _result. It stays valid only for the call.
 */
typedef void (*PifEvtVl53l1xRead)(PifVl53l1x *p_owner, BOOL result, const PifVl53l1xResult *p_result);


/**
 * @class StPifVl53l1x
 * @brief ST VL53L1X ranging sensor.
 */
struct StPifVl53l1x
{
	// Read-only Member Variable
	PifId _id;	///< Instance ID
	PifDeviceReg *_p_device;	///< I2C device of the sensor
	PifTask *_p_task;	///< Reading task, or NULL
	PifVl53l1xResult _result;	///< The measurement read last
	PifVl53l1xDistanceMode _distance_mode;	///< Range the device is set up for
	uint16_t _timing_budget;	///< How long one measurement takes, in ms
	uint32_t _inter_measurement;	///< How far apart the measurements are, in ms. 0 while it is left to the device.
	uint8_t _roi_x;	///< Width of the region of interest in SPADs
	uint8_t _roi_y;	///< Height of the region of interest in SPADs
	PifVl53l1xWindow _window;	///< Which measurements the device reports
	BOOL _ranging;	///< TRUE between pifVl53l1x_StartRanging() and pifVl53l1x_StopRanging()

	// Private Member Variable
	uint8_t __interrupt_polarity;	///< Level GPIO1 goes to when a measurement is ready
#ifdef COLLECT_SIGNAL_VL53L1X
	PifCollectSignalChannel __cs[VL_CSF_COUNT];
#endif

	// Private Event Function
	PifEvtVl53l1xRead __evt_read;
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Adds the sensor at addr to the I2C port and sets it up: it waits for the firmware to boot, checks
 *        the model ID, writes the configuration block one register at a time so that it fits through any
 *        port whatever its buffer holds, takes the one measurement that calibrates the VHV and
 *        the phase of the part, and leaves the device stopped in VL53L1X_DISTANCE_MODE_LONG with a timing
 *        budget of 100ms.
 *        It holds the CPU while it waits, for up to PIF_VL53L1X_BOOT_TIMEOUT_MS and then
 *        PIF_VL53L1X_CALIBRATION_TIMEOUT_MS, and nothing else runs meanwhile.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_i2c I2C port the device is on.
 * @param addr Device address on the bus, VL53L1X_I2C_ADDR unless it was moved.
 * @param p_context Context handed to the port functions of the device.
 * @return TRUE on success, FALSE on failure, with pif_error set to E_WRONG_DATA when the model ID is not the
 *         one of a VL53L1X and to E_TIMEOUT when the device never reported itself ready.
 */
BOOL pifVl53l1x_Init(PifVl53l1x *p_owner, PifId id, PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context);

/**
 * @brief Removes the reading task of the sensor, if any, and its device from the port. The device is left
 *        as it is, so it goes on measuring unless pifVl53l1x_StopRanging() was called first.
 * @param p_owner Pointer to the owner instance.
 */
void pifVl53l1x_Clear(PifVl53l1x *p_owner);

/**
 * @brief Moves the device to another address, so that several of them can share a bus. Every other device has
 *        to be held in reset through its XSHUT pin while this one is moved, since they all start at
 *        VL53L1X_I2C_ADDR. The instance follows the device to the new address.
 * @param p_owner Pointer to the owner instance.
 * @param addr New 7 bit address.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_SetI2cAddress(PifVl53l1x *p_owner, uint8_t addr);

/**
 * @brief Tells the device to measure back to back until pifVl53l1x_StopRanging(). One measurement takes the
 *        timing budget, and the next starts either straight after it or at the inter-measurement period.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_StartRanging(PifVl53l1x *p_owner);

/**
 * @brief Stops the measurements. One that is on its way is dropped, and the interrupt it may have left
 *        behind is cleared, so that the next pifVl53l1x_StartRanging() does not read it as a measurement of
 *        its own.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_StopRanging(PifVl53l1x *p_owner);

/**
 * @brief Asks the device whether a measurement is waiting to be read, which it says through the level of its
 *        GPIO1 pin.
 * @param p_owner Pointer to the owner instance.
 * @param p_ready Receives TRUE when one is waiting.
 * @return TRUE when the device answered, otherwise FALSE.
 */
BOOL pifVl53l1x_CheckForDataReady(PifVl53l1x *p_owner, BOOL *p_ready);

/**
 * @brief Clears the interrupt of the device, which frees the result registers for the next measurement. A
 *        measurement that is not cleared holds the ones behind it back.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_ClearInterrupt(PifVl53l1x *p_owner);

/**
 * @brief Reads a whole measurement out of the device in one transfer and leaves it in _result. The interrupt
 *        is not cleared: pifVl53l1x_ClearInterrupt() does that once the measurement has been used.
 * @param p_owner Pointer to the owner instance.
 * @param p_result Receives the measurement. May be NULL, which leaves it in _result alone.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_GetResult(PifVl53l1x *p_owner, PifVl53l1xResult *p_result);

/**
 * @brief Reads the distance of the measurement that is waiting, without the rest of it.
 * @param p_owner Pointer to the owner instance.
 * @param p_distance Receives the distance in mm.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_GetDistance(PifVl53l1x *p_owner, uint16_t *p_distance);

/**
 * @brief Sets the range the device measures over. The timing budget is written again afterwards, because the
 *        two modes count it in different units.
 * @param p_owner Pointer to the owner instance.
 * @param mode One of PifVl53l1xDistanceMode.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_SetDistanceMode(PifVl53l1x *p_owner, PifVl53l1xDistanceMode mode);

/**
 * @brief Sets how long one measurement takes. A longer budget reaches further and is less noisy; a shorter
 *        one gives more measurements a second.
 * @param p_owner Pointer to the owner instance.
 * @param budget1ms 15, 20, 33, 50, 100, 200 or 500 ms. 15 only in VL53L1X_DISTANCE_MODE_SHORT. Anything else
 *        fails with E_INVALID_PARAM.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_SetTimingBudget(PifVl53l1x *p_owner, uint16_t budget1ms);

/**
 * @brief Sets how far apart the starts of the measurements are. It has to be the timing budget or more; the
 *        datasheet asks for the budget plus a few ms, and this call adds that margin itself.
 *
 *        Calling it is not optional for a device that is to go on measuring. pifVl53l1x_StartRanging() uses
 *        the timed mode, in which this period is what starts every measurement after the first: left at 0,
 *        the device measures once and then never raises its data-ready bit again, while answering its
 *        address and reading back perfectly well the whole time.
 * @param p_owner Pointer to the owner instance.
 * @param period1ms Period in ms. 0 fails with E_INVALID_PARAM: see above, it is not "let the device decide".
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_SetInterMeasurementPeriod(PifVl53l1x *p_owner, uint32_t period1ms);

/**
 * @brief Sets the region of interest, the window of SPADs the measurement looks through, which is what
 *        narrows or widens the field of view. The window is centred on the optical centre of the part.
 * @param p_owner Pointer to the owner instance.
 * @param x Width in SPADs, 4 to 16.
 * @param y Height in SPADs, 4 to 16.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_SetRoi(PifVl53l1x *p_owner, uint8_t x, uint8_t y);

/**
 * @brief Moves the region of interest off the optical centre, which points the field of view somewhere else
 *        in the 16 by 16 array. The SPAD numbering is the one of the device.
 * @param p_owner Pointer to the owner instance.
 * @param centre SPAD the window is centred on.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_SetRoiCenter(PifVl53l1x *p_owner, uint8_t centre);

/**
 * @brief Sets the offset the device adds to every distance, which is what a calibration against a target at
 *        a known distance comes to.
 * @param p_owner Pointer to the owner instance.
 * @param offset1mm Offset in mm.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_SetOffset(PifVl53l1x *p_owner, int16_t offset1mm);

/**
 * @brief Reads the offset back out of the device.
 * @param p_owner Pointer to the owner instance.
 * @param p_offset1mm Receives the offset in mm.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_GetOffset(PifVl53l1x *p_owner, int16_t *p_offset1mm);

/**
 * @brief Sets the crosstalk the cover glass over the sensor adds, which a calibration against a target at a
 *        known distance comes to. 0 turns the correction off.
 * @param p_owner Pointer to the owner instance.
 * @param xtalk1cps Crosstalk in counts per second.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_SetXtalk(PifVl53l1x *p_owner, uint16_t xtalk1cps);

/**
 * @brief Reads the crosstalk back out of the device.
 * @param p_owner Pointer to the owner instance.
 * @param p_xtalk1cps Receives the crosstalk in counts per second.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_GetXtalk(PifVl53l1x *p_owner, uint16_t *p_xtalk1cps);

/**
 * @brief Sets the signal a measurement needs before the device calls it valid. The default is 1024 kcps per
 *        SPAD; a lower one reaches further at the cost of more wrong measurements.
 * @param p_owner Pointer to the owner instance.
 * @param signal Threshold in kcps per SPAD.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_SetSignalThreshold(PifVl53l1x *p_owner, uint16_t signal);

/**
 * @brief Sets the spread a measurement may have before the device calls it invalid. The default is 15mm.
 * @param p_owner Pointer to the owner instance.
 * @param sigma1mm Threshold in mm, up to 16383. Anything over that fails with E_INVALID_PARAM.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_SetSigmaThreshold(PifVl53l1x *p_owner, uint16_t sigma1mm);

/**
 * @brief Picks which measurements the device reports through GPIO1 and through the data ready status: every
 *        one of them, or only those a distance threshold picks out.
 * @param p_owner Pointer to the owner instance.
 * @param window One of PifVl53l1xWindow.
 * @param low1mm Low threshold in mm. Ignored by VL53L1X_WINDOW_EVERY_SAMPLE.
 * @param high1mm High threshold in mm. Ignored by VL53L1X_WINDOW_EVERY_SAMPLE.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_SetDistanceThreshold(PifVl53l1x *p_owner, PifVl53l1xWindow window, uint16_t low1mm, uint16_t high1mm);

/**
 * @brief Sets the level GPIO1 goes to when a measurement is ready. The device leaves it active high.
 * @param p_owner Pointer to the owner instance.
 * @param high TRUE for active high, FALSE for active low.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_SetInterruptPolarity(PifVl53l1x *p_owner, BOOL high);

/**
 * @brief Adds a task that polls the device every read_period ms, reads the measurement that is waiting out,
 *        clears the interrupt and gives the measurement to evt_read. A period shorter than the timing budget
 *        costs a few polls that find nothing; a longer one loses no measurement, since the device holds one
 *        until the interrupt is cleared, but the measurements then arrive at the period of the task.
 *        The task only has something to read between pifVl53l1x_StartRanging() and pifVl53l1x_StopRanging().
 * @param p_owner Pointer to the owner instance.
 * @param id Task ID, or PIF_ID_AUTO.
 * @param read_period Period of the polling in ms.
 * @param evt_read Gets each measurement. May be NULL, which reads the measurements and throws them away.
 * @param start Set to TRUE to start the task immediately.
 * @param name Name of the task. If NULL, "VL53L1X" is used.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifVl53l1x_AttachTaskForReading(PifVl53l1x *p_owner, PifId id, uint16_t read_period,
	PifEvtVl53l1xRead evt_read, BOOL start, const char *name);

/**
 * @brief Brings the reading task forward to now instead of leaving it to its next period. Call it from the
 *        edge interrupt of the pin GPIO1 is wired to, on the edge that the interrupt polarity makes the
 *        active one. The task still asks the device whether a measurement is really waiting, so a spurious
 *        edge costs a poll and nothing else.
 * @param p_owner Pointer to the owner instance.
 */
void pifVl53l1x_sigReceiveInterrupt(PifVl53l1x *p_owner);

#ifdef COLLECT_SIGNAL_VL53L1X

/**
 * @brief Adds the selected signals of the sensor to pifCollectSignal as channels.
 * @param p_owner Pointer to the sensor instance.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to add.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifVl53l1x_SetCsFlag(PifVl53l1x *p_owner, uint8_t index, PifVl53l1xCsFlag flag);

/**
 * @brief Removes the selected signals of the sensor from pifCollectSignal.
 * @param p_owner Pointer to the sensor instance.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to remove.
 */
void pifVl53l1x_ResetCsFlag(PifVl53l1x *p_owner, uint8_t index, PifVl53l1xCsFlag flag);

#endif	// COLLECT_SIGNAL_VL53L1X

#ifdef __cplusplus
}
#endif


#endif  // PIF_VL53L1X_H
