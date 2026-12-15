// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_bmx160.h
 * @brief Bosch BMX160 9-axis gyroscope, accelerometer and magnetometer, as a PifImuSensor.
 *
 * pif_bmx160_i2c and pif_bmx160_spi attach the device. All nine axes sit in one run of registers, DATA_0 to
 * DATA_19, so pifBmx160_ReadAll() has them in a single transfer. That is what makes this chip simpler to
 * drive than an MPU-9250, where the magnetometer is a device of its own on an auxiliary bus and every sample
 * costs a second transfer and a status register that has to be read to let the next measurement through.
 *
 * Everything below is named and numbered as in the datasheet, BST-BMX160-DS000-11, revision 1.1 of May 2018.
 * Its 5.2 Sensing Axes Orientation draws one set of axes for the package, and its 2.11.4 Register (0x04-0x17)
 * DATA gives MAG_[X-Z], GYR_[X-Z] and ACC_[X-Z] as the x, y and z axis without telling the three apart: the
 * magnetometer measures along the same axes as the gyroscope and the accelerometer, so all three are
 * registered as IMUS_ALIGN_CW0_DEG and none of them is turned here.
 *
 * The magnetometer is a BMM150 die in the same package, on an internal I2C bus of the chip rather than in its
 * register map. It is set up once, through the indirect MAG_IF registers (pifBmx160_WriteMagReg()), and the
 * chip is then left reading its measurement registers into DATA_0 and on by itself. From there the host only
 * ever reads the data registers.
 *
 * What the magnetometer gives is the raw output of the BMM150, scaled by its nominal 0.3uT per LSB. The
 * per-device trimming of that die, which the datasheet of the BMM150 turns into an absolute field in uT, is
 * not applied: it is not linear in the reading, so it cannot be carried by the gain of a PifImuSensor, and a
 * heading wants the three axes to agree with each other rather than with an absolute field.
 */
#ifndef PIF_BMX160_H
#define PIF_BMX160_H


#include "communication/pif_device_reg.h"
#include "sensor/imu/pif_imu_sensor.h"


#define BMX160_WHO_AM_I_CONST		0xD8	///< Value of the CHIP_ID register

/// Bytes of DATA_0 to DATA_19: magnetometer and its hall resistance, gyroscope, accelerometer.
#define BMX160_DATA_LENGTH			20

#ifndef PIF_BMX160_RESET_DELAY_MS
/// How long pifBmx160_Config() leaves the chip after the soft reset before it reads the chip ID again.
#define PIF_BMX160_RESET_DELAY_MS	5
#endif

#ifndef PIF_BMX160_PMU_TIMEOUT_MS
/// How many times a power mode change is asked about before it is given up on. The slowest is the gyroscope
/// coming out of suspend, which the datasheet puts at 80ms. 0 asks once and does not wait at all.
#define PIF_BMX160_PMU_TIMEOUT_MS	120
#endif

#ifndef PIF_BMX160_PMU_POLL_MS
/// How long to leave the chip between two of those. 0 for a platform where nothing advances the clock while
/// the setup blocks.
#define PIF_BMX160_PMU_POLL_MS		1
#endif

#ifndef PIF_BMX160_MAG_DELAY_MS
/// How long each step of the magnetometer setup is left before the next one. The indirect interface carries
/// the write over the internal bus after the register is written, and nothing reports when it is done.
#define PIF_BMX160_MAG_DELAY_MS		2
#endif


/**
 * @brief Register addresses, named as in the datasheet.
 */
typedef enum EnPifBmx160Reg
{
	BMX160_REG_CHIP_ID			= 0x00,
	BMX160_REG_ERR_REG			= 0x02,
	BMX160_REG_PMU_STATUS		= 0x03,
	BMX160_REG_DATA_0			= 0x04,		///< Magnetometer X, 2 bytes, LSB first
	BMX160_REG_DATA_2			= 0x06,		///< Magnetometer Y
	BMX160_REG_DATA_4			= 0x08,		///< Magnetometer Z
	BMX160_REG_DATA_6			= 0x0A,		///< Hall resistance of the magnetometer
	BMX160_REG_DATA_8			= 0x0C,		///< Gyroscope X, 6 bytes for the three axes
	BMX160_REG_DATA_14			= 0x12,		///< Accelerometer X, 6 bytes for the three axes
	BMX160_REG_SENSORTIME_0		= 0x18,		///< 3 bytes
	BMX160_REG_STATUS			= 0x1B,
	BMX160_REG_INT_STATUS_0		= 0x1C,
	BMX160_REG_INT_STATUS_1		= 0x1D,
	BMX160_REG_INT_STATUS_2		= 0x1E,
	BMX160_REG_INT_STATUS_3		= 0x1F,
	BMX160_REG_TEMPERATURE_0	= 0x20,		///< 2 bytes, LSB first
	BMX160_REG_FIFO_LENGTH_0	= 0x22,		///< 2 bytes
	BMX160_REG_FIFO_DATA		= 0x24,

	BMX160_REG_ACC_CONF			= 0x40,
	BMX160_REG_ACC_RANGE		= 0x41,
	BMX160_REG_GYR_CONF			= 0x42,
	BMX160_REG_GYR_RANGE		= 0x43,
	BMX160_REG_MAG_CONF			= 0x44,
	BMX160_REG_FIFO_DOWNS		= 0x45,
	BMX160_REG_FIFO_CONFIG_0	= 0x46,
	BMX160_REG_FIFO_CONFIG_1	= 0x47,
	BMX160_REG_MAG_IF_0			= 0x4C,		///< Manual mode, offset and burst length of the automatic read
	BMX160_REG_MAG_IF_1			= 0x4D,		///< Register the automatic read starts at
	BMX160_REG_MAG_IF_2			= 0x4E,		///< Register a manual write goes to, and what carries it out
	BMX160_REG_MAG_IF_3			= 0x4F,		///< Data of a manual write
	BMX160_REG_INT_EN_0			= 0x50,
	BMX160_REG_INT_EN_1			= 0x51,
	BMX160_REG_INT_EN_2			= 0x52,
	BMX160_REG_INT_OUT_CTRL		= 0x53,
	BMX160_REG_INT_LATCH		= 0x54,
	BMX160_REG_INT_MAP_0		= 0x55,
	BMX160_REG_INT_MAP_1		= 0x56,
	BMX160_REG_INT_MAP_2		= 0x57,
	BMX160_REG_IF_CONF			= 0x6B,
	BMX160_REG_SELF_TEST		= 0x6D,
	BMX160_REG_NV_CONF			= 0x70,
	BMX160_REG_OFFSET_0			= 0x71,		///< Accelerometer offsets, 3 bytes
	BMX160_REG_OFFSET_3			= 0x74,		///< Gyroscope offsets, 3 bytes
	BMX160_REG_OFFSET_6			= 0x77,
	BMX160_REG_STEP_CNT_0		= 0x78,		///< 2 bytes
	BMX160_REG_STEP_CONF_0		= 0x7A,
	BMX160_REG_STEP_CONF_1		= 0x7B,
	BMX160_REG_CMD				= 0x7E,
	/// Reading this register once is what switches the chip from I2C to SPI. Nothing of it is data.
	BMX160_REG_SPI_WAKE			= 0x7F
} PifBmx160Reg;


// Register : ERR_REG(0x02)

/** @name BMX160 ERR_REG(0x02) register
 *  @{
 */
#define BMX160_ER_FATAL_ERR_MASK		0x01	///< Mask of the ER_FATAL_ERR field
#define BMX160_ER_ERR_CODE_MASK			0x1E	///< Mask of the ER_ERR_CODE field
#define BMX160_ER_I2C_FAIL_ERR_MASK		0x20	///< Mask of the ER_I2C_FAIL_ERR field
#define BMX160_ER_DROP_CMD_ERR_MASK		0x40	///< Mask of the ER_DROP_CMD_ERR field
#define BMX160_ER_MAG_DRDY_ERR_MASK		0x80	///< Mask of the ER_MAG_DRDY_ERR field
/** @} */


// Register : PMU_STATUS(0x03)

/** @name BMX160 PMU_STATUS(0x03) register
 *  @{
 */
/**
 * @brief Power mode of one of the three sensors, as PMU_STATUS reports it.
 */
typedef enum EnPifBmx160PmuMode
{
	BMX160_PMU_SUSPEND		= 0,	///< Off
	BMX160_PMU_NORMAL		= 1,	///< Measuring
	BMX160_PMU_LOW_POWER	= 2		///< Accelerometer low power, or fast start-up of the gyroscope
} PifBmx160PmuMode;

#define BMX160_PS_MAG_PMU(N)		(N)	///< Puts N into the PS_MAG_PMU field
#define BMX160_PS_GYR_PMU(N)		((N) << 2)	///< Puts N into the PS_GYR_PMU field
#define BMX160_PS_ACC_PMU(N)		((N) << 4)	///< Puts N into the PS_ACC_PMU field

#define BMX160_PS_MAG_PMU_MASK		0x03	///< Mask of the PS_MAG_PMU field
#define BMX160_PS_GYR_PMU_MASK		0x0C	///< Mask of the PS_GYR_PMU field
#define BMX160_PS_ACC_PMU_MASK		0x30	///< Mask of the PS_ACC_PMU field
/** @} */


// Register : STATUS(0x1B)

/** @name BMX160 STATUS(0x1B) register
 *  @{
 */
#define BMX160_S_GYR_SELF_TEST_OK_MASK	0x02	///< Mask of the S_GYR_SELF_TEST_OK field
#define BMX160_S_MAG_MAN_OP_MASK		0x04	///< Mask of the S_MAG_MAN_OP field
#define BMX160_S_FOC_RDY_MASK			0x08	///< Mask of the S_FOC_RDY field
#define BMX160_S_NVM_RDY_MASK			0x10	///< Mask of the S_NVM_RDY field
#define BMX160_S_DRDY_MAG_MASK			0x20	///< Mask of the S_DRDY_MAG field
#define BMX160_S_DRDY_GYR_MASK			0x40	///< Mask of the S_DRDY_GYR field
#define BMX160_S_DRDY_ACC_MASK			0x80	///< Mask of the S_DRDY_ACC field
/** @} */


// Register : ACC_CONF(0x40)

/** @name BMX160 ACC_CONF(0x40) register
 *  @{
 */
/**
 * @brief Bits 3-0 (acc_odr): output data rate of the accelerometer, 100 * 2^(n - 8) Hz.
 */
typedef enum EnPifBmx160AccOdr
{
	BMX160_ACC_ODR_25_32HZ	= 0x01,
	BMX160_ACC_ODR_25_16HZ	= 0x02,
	BMX160_ACC_ODR_25_8HZ	= 0x03,
	BMX160_ACC_ODR_25_4HZ	= 0x04,
	BMX160_ACC_ODR_25_2HZ	= 0x05,
	BMX160_ACC_ODR_25HZ		= 0x06,
	BMX160_ACC_ODR_50HZ		= 0x07,
	BMX160_ACC_ODR_100HZ	= 0x08,
	BMX160_ACC_ODR_200HZ	= 0x09,
	BMX160_ACC_ODR_400HZ	= 0x0A,
	BMX160_ACC_ODR_800HZ	= 0x0B,
	BMX160_ACC_ODR_1600HZ	= 0x0C
} PifBmx160AccOdr;

/**
 * @brief Bits 6-4 (acc_bwp): filter of the accelerometer, in normal power mode.
 */
typedef enum EnPifBmx160AccBwp
{
	BMX160_ACC_BWP_OSR4		= 0x00 << 4,	///< Oversampled 4 times, the widest band
	BMX160_ACC_BWP_OSR2		= 0x01 << 4,	///< Oversampled twice
	BMX160_ACC_BWP_NORMAL	= 0x02 << 4		///< The filter the datasheet calls normal mode
} PifBmx160AccBwp;

#define BMX160_AC_ACC_US(N)			((N) << 7)	///< Puts N into the AC_ACC_US field

#define BMX160_AC_ACC_ODR_MASK		0x0F	///< Mask of the AC_ACC_ODR field
#define BMX160_AC_ACC_BWP_MASK		0x70	///< Mask of the AC_ACC_BWP field
#define BMX160_AC_ACC_US_MASK		0x80	///< Mask of the AC_ACC_US field
/** @} */


// Register : ACC_RANGE(0x41)

/** @name BMX160 ACC_RANGE(0x41) register
 *  @{
 */
/**
 * @brief Bits 3-0 (acc_range): range of the accelerometer. The values are not a scale: they are the ones the
 *        datasheet gives, and every other value is reserved.
 */
typedef enum EnPifBmx160AccRange
{
	BMX160_ACC_RANGE_2G		= 0x03,	///< 16384 LSB/g
	BMX160_ACC_RANGE_4G		= 0x05,	///< 8192 LSB/g
	BMX160_ACC_RANGE_8G		= 0x08,	///< 4096 LSB/g
	BMX160_ACC_RANGE_16G	= 0x0C	///< 2048 LSB/g
} PifBmx160AccRange;

#define BMX160_AR_ACC_RANGE_MASK	0x0F	///< Mask of the AR_ACC_RANGE field
/** @} */


// Register : GYR_CONF(0x42)

/** @name BMX160 GYR_CONF(0x42) register
 *  @{
 */
/**
 * @brief Bits 3-0 (gyr_odr): output data rate of the gyroscope, 100 * 2^(n - 8) Hz.
 */
typedef enum EnPifBmx160GyrOdr
{
	BMX160_GYR_ODR_25HZ		= 0x06,
	BMX160_GYR_ODR_50HZ		= 0x07,
	BMX160_GYR_ODR_100HZ	= 0x08,
	BMX160_GYR_ODR_200HZ	= 0x09,
	BMX160_GYR_ODR_400HZ	= 0x0A,
	BMX160_GYR_ODR_800HZ	= 0x0B,
	BMX160_GYR_ODR_1600HZ	= 0x0C,
	BMX160_GYR_ODR_3200HZ	= 0x0D
} PifBmx160GyrOdr;

/**
 * @brief Bits 5-4 (gyr_bwp): filter of the gyroscope.
 */
typedef enum EnPifBmx160GyrBwp
{
	BMX160_GYR_BWP_OSR4		= 0x00 << 4,	///< Oversampled 4 times, the widest band
	BMX160_GYR_BWP_OSR2		= 0x01 << 4,	///< Oversampled twice
	BMX160_GYR_BWP_NORMAL	= 0x02 << 4		///< The filter the datasheet calls normal mode
} PifBmx160GyrBwp;

#define BMX160_GC_GYR_ODR_MASK		0x0F	///< Mask of the GC_GYR_ODR field
#define BMX160_GC_GYR_BWP_MASK		0x30	///< Mask of the GC_GYR_BWP field
/** @} */


// Register : GYR_RANGE(0x43)

/** @name BMX160 GYR_RANGE(0x43) register
 *  @{
 */
/**
 * @brief Bits 2-0 (gyr_range): range of the gyroscope. Halving the range doubles the gain.
 */
typedef enum EnPifBmx160GyrRange
{
	BMX160_GYR_RANGE_2000DPS	= 0x00,	///< 16.4 LSB/dps
	BMX160_GYR_RANGE_1000DPS	= 0x01,	///< 32.8 LSB/dps
	BMX160_GYR_RANGE_500DPS		= 0x02,	///< 65.6 LSB/dps
	BMX160_GYR_RANGE_250DPS		= 0x03,	///< 131.2 LSB/dps
	BMX160_GYR_RANGE_125DPS		= 0x04	///< 262.4 LSB/dps
} PifBmx160GyrRange;

#define BMX160_GR_GYR_RANGE_MASK	0x07	///< Mask of the GR_GYR_RANGE field
/** @} */


// Register : MAG_CONF(0x44)

/** @name BMX160 MAG_CONF(0x44) register
 *  @{
 */
/**
 * @brief Bits 3-0 (mag_odr): rate at which the chip reads the magnetometer over its internal bus.
 */
typedef enum EnPifBmx160MagOdr
{
	BMX160_MAG_ODR_25_32HZ	= 0x01,
	BMX160_MAG_ODR_25_16HZ	= 0x02,
	BMX160_MAG_ODR_25_8HZ	= 0x03,
	BMX160_MAG_ODR_25_4HZ	= 0x04,
	BMX160_MAG_ODR_25_2HZ	= 0x05,
	BMX160_MAG_ODR_25HZ		= 0x06,
	BMX160_MAG_ODR_50HZ		= 0x07,
	BMX160_MAG_ODR_100HZ	= 0x08,
	BMX160_MAG_ODR_200HZ	= 0x09,
	BMX160_MAG_ODR_400HZ	= 0x0A,
	BMX160_MAG_ODR_800HZ	= 0x0B
} PifBmx160MagOdr;

#define BMX160_MC_MAG_ODR_MASK		0x0F	///< Mask of the MC_MAG_ODR field
/** @} */


// Register : MAG_IF_0(0x4C)

/** @name BMX160 MAG_IF_0(0x4C) register
 *  @{
 */
/**
 * @brief Bits 1-0 (mag_rd_burst): bytes the chip reads of the magnetometer each time, in automatic mode.
 */
typedef enum EnPifBmx160MagRdBurst
{
	BMX160_MAG_RD_BURST_1		= 0x00,
	BMX160_MAG_RD_BURST_2		= 0x01,
	BMX160_MAG_RD_BURST_6		= 0x02,
	BMX160_MAG_RD_BURST_8		= 0x03	///< The three axes and the hall resistance, which is what DATA_0 holds
} PifBmx160MagRdBurst;

#define BMX160_MI0_MAG_OFFSET(N)		((N) << 2)	///< Puts N into the MI0_MAG_OFFSET field
#define BMX160_MI0_MAG_MANUAL_EN(N)		((N) << 7)	///< Puts N into the MI0_MAG_MANUAL_EN field

#define BMX160_MI0_MAG_RD_BURST_MASK	0x03	///< Mask of the MI0_MAG_RD_BURST field
#define BMX160_MI0_MAG_OFFSET_MASK		0x3C	///< Mask of the MI0_MAG_OFFSET field
#define BMX160_MI0_MAG_MANUAL_EN_MASK	0x80	///< Mask of the MI0_MAG_MANUAL_EN field
/** @} */


// Registers of the BMM150 die, reached through the indirect interface above

/** @name BMX160 registers of the magnetometer die
 *  @{
 */
#define BMX160_MAG_REG_DATA_X_LSB	0x42	///< First of the 8 measurement registers
#define BMX160_MAG_REG_POWER		0x4B	///< Power control: bit 0 takes the die out of suspend
#define BMX160_MAG_REG_OP_MODE		0x4C	///< Operation mode, rate and self test
#define BMX160_MAG_REG_REP_XY		0x51	///< Repetitions of the X and Y axes, (n + 1) * 2
#define BMX160_MAG_REG_REP_Z		0x52	///< Repetitions of the Z axis, n + 1

#define BMX160_MAG_POWER_ON			0x01	///< POWER with the power bit set
#define BMX160_MAG_OP_MODE_FORCED	0x02	///< OP_MODE: one measurement per trigger, which the chip gives

/// Repetitions of the regular preset of the datasheet: 9 on X and Y, 15 on Z.
#define BMX160_MAG_REP_XY_REGULAR	0x04
#define BMX160_MAG_REP_Z_REGULAR	0x0E
/** @} */


// Register : CMD(0x7E)

/** @name BMX160 CMD(0x7E) register
 *  @{
 */
/**
 * @brief Commands written to the CMD register.
 */
typedef enum EnPifBmx160Cmd
{
	BMX160_CMD_START_FOC		= 0x03,
	BMX160_CMD_ACC_SUSPEND		= 0x10,
	BMX160_CMD_ACC_NORMAL		= 0x11,
	BMX160_CMD_ACC_LOW_POWER	= 0x12,
	BMX160_CMD_GYR_SUSPEND		= 0x14,
	BMX160_CMD_GYR_NORMAL		= 0x15,
	BMX160_CMD_GYR_FAST_START	= 0x17,
	BMX160_CMD_MAG_SUSPEND		= 0x18,
	BMX160_CMD_MAG_NORMAL		= 0x19,
	BMX160_CMD_MAG_LOW_POWER	= 0x1A,
	BMX160_CMD_PROG_NVM			= 0xA0,
	BMX160_CMD_FIFO_FLUSH		= 0xB0,
	BMX160_CMD_INT_RESET		= 0xB1,
	BMX160_CMD_SOFT_RESET		= 0xB6,
	BMX160_CMD_STEP_CNT_CLR		= 0xB2
} PifBmx160Cmd;
/** @} */


/**
 * @class StPifBmx160
 * @brief Bosch BMX160 gyroscope, accelerometer and magnetometer.
 */
typedef struct StPifBmx160
{
	// Public Member Variable
	uint8_t gyro_scale;		///< Divider of the raw gyro values, 0 for none
	uint8_t accel_scale;	///< Divider of the raw accelerometer values, 0 for none
	uint8_t temp_scale;		///< Multiplier of the temperature

	// Read-only Member Variable
	PifId _id;					///< Instance ID
	PifDeviceReg *_p_device;	///< I2C or SPI device of the sensor
	BOOL _has_mag;				///< TRUE once the magnetometer die answered and was set up

	// Private Member Variable
	PifImuSensor *__p_imu_sensor;
} PifBmx160;


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Resets the chip, checks its chip ID, brings the accelerometer, the gyroscope and the magnetometer
 *        interface into normal mode, sets up the magnetometer die and registers all three sensors with an
 *        IMU sensor. It holds the CPU for some 100ms, most of it the gyroscope leaving suspend.
 *
 *        A magnetometer that does not answer is not a failure: _has_mag is left FALSE, the gyroscope and the
 *        accelerometer are registered as they are, and the chip flies without a heading.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_imu_sensor IMU sensor the driver registers its sensors with.
 * @return TRUE on success, FALSE when a parameter is wrong, the chip ID is not the one of a BMX160, a power
 *         mode was not reached or a transfer failed.
 */
BOOL pifBmx160_Config(PifBmx160 *p_owner, PifId id, PifImuSensor *p_imu_sensor);

/**
 * @brief Takes the three sensors back out of the IMU sensor. The device itself is removed from its port by
 *        pifBmx160I2c_Clear() or pifBmx160Spi_Clear(), which call this first.
 * @param p_owner Pointer to the owner instance.
 */
void pifBmx160_Detach(PifBmx160 *p_owner);

/**
 * @brief Writes one register of the magnetometer die over the internal bus, through the indirect interface.
 *        The chip has to be in manual mode for this, which pifBmx160_SetupMag() puts it in.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register of the magnetometer die.
 * @param value Value to write.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmx160_WriteMagReg(PifBmx160 *p_owner, uint8_t reg, uint8_t value);

/**
 * @brief Sets the magnetometer die up and leaves the chip reading its eight measurement registers into
 *        DATA_0 and on, at mag_odr. pifBmx160_Config() does this; it is here for a setup that wants another
 *        rate or another preset afterwards.
 * @param p_owner Pointer to the owner instance.
 * @param mag_odr Rate at which the chip reads the die, one of PifBmx160MagOdr.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmx160_SetupMag(PifBmx160 *p_owner, PifBmx160MagOdr mag_odr);

/**
 * @brief Sets the output data rate and the filter of the gyroscope.
 * @param p_owner Pointer to the owner instance.
 * @param odr One of PifBmx160GyrOdr.
 * @param bwp One of PifBmx160GyrBwp.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmx160_SetGyroConf(PifBmx160 *p_owner, PifBmx160GyrOdr odr, PifBmx160GyrBwp bwp);

/**
 * @brief Sets the output data rate and the filter of the accelerometer.
 * @param p_owner Pointer to the owner instance.
 * @param odr One of PifBmx160AccOdr.
 * @param bwp One of PifBmx160AccBwp.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmx160_SetAccelConf(PifBmx160 *p_owner, PifBmx160AccOdr odr, PifBmx160AccBwp bwp);

/**
 * @brief Sets the gyroscope range and the matching gain of the IMU sensor.
 * @param p_owner Pointer to the owner instance.
 * @param range Gyroscope range.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmx160_SetGyroRange(PifBmx160 *p_owner, PifBmx160GyrRange range);

/**
 * @brief Sets the accelerometer range and the matching gain of the IMU sensor.
 * @param p_owner Pointer to the owner instance.
 * @param range Accelerometer range.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmx160_SetAccelRange(PifBmx160 *p_owner, PifBmx160AccRange range);

/**
 * @brief Reads the raw gyro values of the 3 axes, divided by gyro_scale when it is not 0.
 * @param p_owner Pointer to the owner instance.
 * @param p_gyro Receives the values of the 3 axes.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmx160_ReadGyro(PifBmx160 *p_owner, int16_t *p_gyro);

/**
 * @brief Reads the raw accelerometer values of the 3 axes, divided by accel_scale when it is not 0.
 * @param p_owner Pointer to the owner instance.
 * @param p_accel Receives the values of the 3 axes.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmx160_ReadAccel(PifBmx160 *p_owner, int16_t *p_accel);

/**
 * @brief Reads the magnetometer out of the data registers the chip keeps it in. It is the read function the
 *        IMU sensor is given.
 * @param p_owner Pointer to the owner instance.
 * @param p_mag Receives the values of the 3 axes, each shifted down to the bits that are measurement.
 * @return TRUE on success, FALSE when there is no magnetometer or the transfer failed.
 */
BOOL pifBmx160_ReadMag(PifBmx160 *p_owner, int16_t *p_mag);

/**
 * @brief Reads all nine axes in one transfer, which is what the chip lays its registers out for. Any of the
 *        three pointers may be NULL.
 * @param p_owner Pointer to the owner instance.
 * @param p_mag Receives the 3 axes of the magnetometer, or NULL.
 * @param p_gyro Receives the 3 axes of the gyroscope, or NULL.
 * @param p_accel Receives the 3 axes of the accelerometer, or NULL.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmx160_ReadAll(PifBmx160 *p_owner, int16_t *p_mag, int16_t *p_gyro, int16_t *p_accel);

/**
 * @brief Reads the temperature in degrees C, multiplied by temp_scale.
 * @param p_owner Pointer to the owner instance.
 * @param p_temperature Receives the temperature.
 * @return TRUE on success, FALSE on failure or while the chip has no valid temperature.
 */
BOOL pifBmx160_ReadTemperature(PifBmx160 *p_owner, int16_t *p_temperature);

#ifdef __cplusplus
}
#endif


#endif  // PIF_BMX160_H
