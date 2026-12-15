// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_bmp388.h
 * @brief Bosch BMP388 barometric pressure and temperature sensor on I2C or SPI.
 *
 * pif_bmp388_i2c and pif_bmp388_spi attach the device. A task can trigger forced measurements and give the
 * pressure in hPa and the temperature in degrees C to evt_read, exactly as pif_bmp280 does.
 *
 * What differs from a BMP280 is the compensation: the trimming of this chip is 21 bytes that the datasheet
 * turns into floating point coefficients once, at setup, and the compensation itself is then a handful of
 * polynomials rather than the fixed point of the older part. Over SPI every read starts with a byte that is
 * not data, which the driver leaves out.
 */
#ifndef PIF_BMP388_H
#define PIF_BMP388_H


#include "communication/pif_device_reg.h"
#include "core/pif_task_manager.h"
#include "sensor/pif_sensor_event.h"


#define BMP388_WHO_AM_I_CONST	0x50	///< Value of the CHIP_ID register of a BMP388
#define BMP390_WHO_AM_I_CONST	0x60	///< Value of the CHIP_ID register of a BMP390, driven the same way

/// Bytes of the trimming, NVM_PAR_T1 to NVM_PAR_P11, read in one run from CALIB_DATA.
#define BMP388_CALIB_LENGTH		21


/**
 * @brief Register addresses, named as in the datasheet.
 */
typedef enum EnPifBmp388Reg
{
	BMP388_REG_CHIP_ID			= 0x00,	///< Chip ID
	BMP388_REG_ERR_REG			= 0x02,	///< Fatal, command and configuration errors
	BMP388_REG_STATUS			= 0x03,	///< Command and data ready
	BMP388_REG_DATA_0			= 0x04,	///< Pressure, 3 bytes LSB first, then temperature, 3 bytes
	BMP388_REG_SENSORTIME_0		= 0x0C,	///< 3 bytes
	BMP388_REG_EVENT			= 0x10,
	BMP388_REG_INT_STATUS		= 0x11,
	BMP388_REG_FIFO_LENGTH_0	= 0x12,	///< 2 bytes
	BMP388_REG_FIFO_DATA		= 0x14,
	BMP388_REG_FIFO_WTM_0		= 0x15,	///< 2 bytes
	BMP388_REG_FIFO_CONFIG_1	= 0x17,
	BMP388_REG_FIFO_CONFIG_2	= 0x18,
	BMP388_REG_INT_CTRL			= 0x19,
	BMP388_REG_IF_CONF			= 0x1A,
	BMP388_REG_PWR_CTRL			= 0x1B,	///< What measures, and in which mode
	BMP388_REG_OSR				= 0x1C,	///< Oversampling of the pressure and the temperature
	BMP388_REG_ODR				= 0x1D,	///< Rate of normal mode
	BMP388_REG_CONFIG			= 0x1F,	///< IIR filter
	BMP388_REG_CALIB_DATA		= 0x31,	///< First of the trimming registers, 0x31 to 0x45
	BMP388_REG_CMD				= 0x7E	///< Soft reset and FIFO flush
} PifBmp388Reg;


// Register : ERR_REG(0x02)

/** @name BMP388 ERR_REG(0x02) register
 *  @{
 */
#define BMP388_E_FATAL_ERR_MASK		0x01	///< Mask of the E_FATAL_ERR field
#define BMP388_E_CMD_ERR_MASK		0x02	///< Mask of the E_CMD_ERR field
#define BMP388_E_CONF_ERR_MASK		0x04	///< Mask of the E_CONF_ERR field
/** @} */


// Register : STATUS(0x03)

/** @name BMP388 STATUS(0x03) register
 *  @{
 */
#define BMP388_S_CMD_RDY_MASK		0x10	///< Mask of the S_CMD_RDY field
#define BMP388_S_DRDY_PRESS_MASK	0x20	///< Mask of the S_DRDY_PRESS field
#define BMP388_S_DRDY_TEMP_MASK		0x40	///< Mask of the S_DRDY_TEMP field
/** @} */


// Register : PWR_CTRL(0x1B)

/** @name BMP388 PWR_CTRL(0x1B) register
 *  @{
 */
/**
 * @brief Bits 5-4 (mode): power mode.
 */
typedef enum EnPifBmp388Mode
{
	BMP388_MODE_SLEEP		= 0 << 4,	///< No measurement
	BMP388_MODE_FORCED		= 1 << 4,	///< One measurement, then sleep
	BMP388_MODE_NORMAL		= 3 << 4	///< Measurements at the rate of the ODR register
} PifBmp388Mode;

#define BMP388_PC_PRESS_EN(N)		(N)	///< Puts N into the PC_PRESS_EN field
#define BMP388_PC_TEMP_EN(N)		((N) << 1)	///< Puts N into the PC_TEMP_EN field

#define BMP388_PC_PRESS_EN_MASK		0x01	///< Mask of the PC_PRESS_EN field
#define BMP388_PC_TEMP_EN_MASK		0x02	///< Mask of the PC_TEMP_EN field
#define BMP388_MODE_MASK			0x30	///< Mask of the MODE field
/** @} */


// Register : OSR(0x1C)

/** @name BMP388 OSR(0x1C) register
 *  @{
 */
/**
 * @brief Bits 2-0 (osr_p): oversampling of the pressure.
 */
typedef enum EnPifBmp388OsrP
{
	BMP388_OSR_P_X1			= 0,
	BMP388_OSR_P_X2			= 1,
	BMP388_OSR_P_X4			= 2,
	BMP388_OSR_P_X8			= 3,
	BMP388_OSR_P_X16		= 4,
	BMP388_OSR_P_X32		= 5
} PifBmp388OsrP;

/**
 * @brief Bits 5-3 (osr_t): oversampling of the temperature.
 */
typedef enum EnPifBmp388OsrT
{
	BMP388_OSR_T_X1			= 0 << 3,
	BMP388_OSR_T_X2			= 1 << 3,
	BMP388_OSR_T_X4			= 2 << 3,
	BMP388_OSR_T_X8			= 3 << 3,
	BMP388_OSR_T_X16		= 4 << 3,
	BMP388_OSR_T_X32		= 5 << 3
} PifBmp388OsrT;

#define BMP388_OSR_P_MASK		0x07	///< Mask of the OSR_P field
#define BMP388_OSR_T_MASK		0x38	///< Mask of the OSR_T field
/** @} */


// Register : CONFIG(0x1F)

/** @name BMP388 CONFIG(0x1F) register
 *  @{
 */
/**
 * @brief Bits 3-1 (iir_filter): coefficient of the IIR filter.
 */
typedef enum EnPifBmp388Filter
{
	BMP388_FILTER_OFF		= 0 << 1,
	BMP388_FILTER_X1		= 1 << 1,
	BMP388_FILTER_X3		= 2 << 1,
	BMP388_FILTER_X7		= 3 << 1,
	BMP388_FILTER_X15		= 4 << 1,
	BMP388_FILTER_X31		= 5 << 1,
	BMP388_FILTER_X63		= 6 << 1,
	BMP388_FILTER_X127		= 7 << 1
} PifBmp388Filter;

#define BMP388_FILTER_MASK		0x0E	///< Mask of the FILTER field
/** @} */


// Register : CMD(0x7E)

/** @name BMP388 CMD(0x7E) register
 *  @{
 */
#define BMP388_CMD_FIFO_FLUSH	0xB0	///< Empties the FIFO
#define BMP388_CMD_SOFT_RESET	0xB6	///< Resets the chip, trimming and all
/** @} */


#ifndef PIF_BMP388_RESET_DELAY_MS
/// How long pifBmp388_Config() leaves the chip after the soft reset before it reads from it again. The
/// datasheet puts the start-up time at 2ms.
#define PIF_BMP388_RESET_DELAY_MS	5
#endif


/**
 * @brief Step of the measurement task.
 */
typedef enum EnPifBmp388State
{
	BMP388_STATE_IDLE,		///< Not measuring
	BMP388_STATE_START,		///< A measurement is to be started
	BMP388_STATE_TRIGGER,	///< Forced mode is being set
	BMP388_STATE_WAIT,		///< Waiting for the measurement to finish
	BMP388_STATE_READ,		///< Reading the result
	BMP388_STATE_CALCURATE	///< Compensating the result
} PifBmp388State;


/**
 * @class StPifBmp388CalibParam
 * @brief Trimming of the chip, as the datasheet (section 8.4) turns the 21 bytes of NVM into coefficients,
 *        and t_lin, the compensated temperature that the pressure compensation needs.
 */
typedef struct StPifBmp388CalibParam
{
	float par_t1;	///< Quantized trimming coefficient par_t1 of the datasheet
	float par_t2;	///< Quantized trimming coefficient par_t2 of the datasheet
	float par_t3;	///< Quantized trimming coefficient par_t3 of the datasheet
	float par_p1;	///< Quantized trimming coefficient par_p1 of the datasheet
	float par_p2;	///< Quantized trimming coefficient par_p2 of the datasheet
	float par_p3;	///< Quantized trimming coefficient par_p3 of the datasheet
	float par_p4;	///< Quantized trimming coefficient par_p4 of the datasheet
	float par_p5;	///< Quantized trimming coefficient par_p5 of the datasheet
	float par_p6;	///< Quantized trimming coefficient par_p6 of the datasheet
	float par_p7;	///< Quantized trimming coefficient par_p7 of the datasheet
	float par_p8;	///< Quantized trimming coefficient par_p8 of the datasheet
	float par_p9;	///< Quantized trimming coefficient par_p9 of the datasheet
	float par_p10;	///< Quantized trimming coefficient par_p10 of the datasheet
	float par_p11;	///< Quantized trimming coefficient par_p11 of the datasheet
	float t_lin;	///< Compensated temperature of the last compensation, used by the pressure compensation
} PifBmp388CalibParam;


/**
 * @class StPifBmp388
 * @brief Bosch BMP388 sensor.
 */
typedef struct StPifBmp388
{
	// Public Member Variable

	// Read-only Member Variable
	PifId _id;					///< Instance ID
	PifDeviceReg *_p_device;	///< I2C or SPI device of the sensor
	uint8_t _chip_id;			///< What its CHIP_ID register read: a BMP388 or a BMP390
	uint8_t _osr_p;				///< Pressure oversampling in use
	uint8_t _osr_t;				///< Temperature oversampling in use
	PifTask *_p_task;			///< Measurement task, or NULL

	// Private Member Variable
	PifBmp388CalibParam __calib_param;
	uint16_t __read_period;
	uint16_t __delay;
	PifBmp388State __state;
	uint32_t __start_time;
	int32_t __raw_pressure;
	int32_t __raw_temperature;
	BOOL __dummy_read;			///< Over SPI every read starts with a byte that is not data

	// Private Event Function
	PifEvtBaroRead __evt_read;
} PifBmp388;


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tells whether a CHIP_ID value is one of the chips this driver takes.
 * @param chip_id Value of the CHIP_ID register.
 * @return TRUE when it is a BMP388 or a BMP390, FALSE otherwise.
 */
BOOL pifBmp388_IsChipId(uint8_t chip_id);

/**
 * @brief Resets the chip, reads its trimming, turns both measurements on and sets the filter and the
 *        oversampling. Called by pifBmp388I2c_Init() and pifBmp388Spi_Init(). It holds the CPU for a few ms.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmp388_Config(PifBmp388 *p_owner, PifId id);

/**
 * @brief Sets the oversampling of the pressure and the temperature, and with it the measurement time.
 * @param p_owner Pointer to the owner instance.
 * @param osr_p One of PifBmp388OsrP.
 * @param osr_t One of PifBmp388OsrT.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmp388_SetOverSamplingRate(PifBmp388 *p_owner, uint8_t osr_p, uint8_t osr_t);

/**
 * @brief Sets the coefficient of the IIR filter.
 * @param p_owner Pointer to the owner instance.
 * @param filter One of PifBmp388Filter.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmp388_SetFilter(PifBmp388 *p_owner, PifBmp388Filter filter);

/**
 * @brief Asks the device for one measurement, in forced mode, and returns at once. It takes roughly as long
 *        as pifBmp388_ReadRawData() should be left before it is first asked, after which that call reports
 *        the result.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE if the measurement was started, otherwise FALSE.
 */
BOOL pifBmp388_StartMeasurement(PifBmp388 *p_owner);

/**
 * @brief Reads the measurement that pifBmp388_StartMeasurement() asked for, waiting for nothing. FALSE means
 *        the sample is not there yet, so ask again from a later release of the task rather than looping
 *        here: the device is what says when the measurement is over, and holding the CPU until it does would
 *        delay every other task by the whole measurement. FALSE also covers a failed transfer, which means
 *        the same thing to a caller that is going to ask again.
 *        pifBmp388_AttachTaskForReading() does all of this and hands over compensated values, so prefer it
 *        unless the reading has to be driven by hand.
 * @param p_owner Pointer to the owner instance.
 * @param p_pressure Receives the raw pressure.
 * @param p_temperature Receives the raw temperature.
 * @return TRUE when the sample was read, FALSE while it is not ready or on failure.
 */
BOOL pifBmp388_ReadRawData(PifBmp388 *p_owner, int32_t *p_pressure, int32_t *p_temperature);

/**
 * @brief Compensates the measurement that pifBmp388_StartMeasurement() asked for. It waits for nothing and
 *        reports FALSE while the sample is not ready, exactly as pifBmp388_ReadRawData() does.
 * @param p_owner Pointer to the owner instance.
 * @param p_pressure Receives the pressure in hPa.
 * @param p_temperature Receives the temperature in degrees C.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmp388_ReadBarometric(PifBmp388 *p_owner, float *p_pressure, float *p_temperature);

/**
 * @brief Adds a task that triggers a forced measurement every read_period ms and gives the result to
 *        evt_read.
 * @param p_owner Pointer to the owner instance.
 * @param id Task ID, or PIF_ID_AUTO.
 * @param read_period Period of the readings in ms.
 * @param evt_read Gets each pressure in hPa and temperature in degrees C.
 * @param start Set to TRUE to start the task immediately.
 * @param name Name of the task. If NULL, "BMP388" is used.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmp388_AttachTaskForReading(PifBmp388 *p_owner, PifId id, uint16_t read_period,
		PifEvtBaroRead evt_read, BOOL start, const char *name);

#ifdef __cplusplus
}
#endif


#endif  // PIF_BMP388_H
