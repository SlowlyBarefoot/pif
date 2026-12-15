// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_ak8963.h
 * @brief AsahiKASEI AK8963 3-axis magnetometer, as the magnetometer of a PifImuSensor.
 *
 * The register map, the modes, the sensitivity in LSb per Gauss and the self test below are the ones in the
 * datasheet. Each device carries the deviation of its three axes in a fuse ROM, and reading that out is the
 * calibration the datasheet asks of a driver: pifAk8963_Config() does it and turns it into the scale that
 * every reading is multiplied by. The self test of the device is pifAk8963_SelfTest(), which the setup does
 * not run: it only says whether the device measures, and leaves nothing behind to correct the readings with.
 *
 * Everything here works on the registers of the device and not on the bus under them, so the same driver
 * serves both: pif_ak8963_i2c attaches one to an I2C port and pif_ak8963_spi to an SPI port. The chip itself
 * has I2C pins only, so the SPI side is for a board that puts its registers on SPI through a bridge of its
 * own.
 *
 * The AK8963 is also the magnetometer inside an MPU-9250, where it sits on the auxiliary bus of the gyroscope
 * rather than on the bus of the host, whichever bus the host speaks. There it is reached through the bypass
 * while it is set up and read out of the external sensor registers afterwards, the way pif_gy86 does it with
 * an HMC5883L.
 */
#ifndef PIF_AK8963_H
#define PIF_AK8963_H


#include "communication/pif_device_reg.h"
#include "sensor/imu/pif_imu_sensor.h"


#define AK8963_WIA_CONST				0x48	///< What the WIA register of an AK8963 reads

#ifndef PIF_AK8963_RESET_DELAY_MS
/// How long pifAk8963_Config() leaves the device after the soft reset before it writes to it again. 0 for a
/// platform where the device is known to answer at once.
#define PIF_AK8963_RESET_DELAY_MS		10
#endif

#ifndef PIF_AK8963_MODE_DELAY_US
/// How long a mode change waits in power down mode before it sets the new mode. The datasheet puts the wait
/// at 100us, and no mode may be entered from another one without it.
#define PIF_AK8963_MODE_DELAY_US		100
#endif

#ifndef PIF_AK8963_MEASURE_TIMEOUT_MS
/// How long one measurement of the self test is given to report itself ready before the self test gives up.
/// The datasheet puts a single measurement at 9ms, and a device that takes longer than this is not measuring
/// at all.
#define PIF_AK8963_MEASURE_TIMEOUT_MS	50
#endif


/**
 * @brief Register addresses.
 */
typedef enum EnPifAk8963Reg
{
	AK8963_REG_WIA					= 0x00,	///< Device ID
	AK8963_REG_INFO					= 0x01,
	AK8963_REG_ST1					= 0x02,
	AK8963_REG_HXL					= 0x03,
	AK8963_REG_HXH					= 0x04,
	AK8963_REG_HYL					= 0x05,
	AK8963_REG_HYH					= 0x06,
	AK8963_REG_HZL					= 0x07,
	AK8963_REG_HZH					= 0x08,
	AK8963_REG_ST2					= 0x09,
	AK8963_REG_CNTL1				= 0x0A,
	AK8963_REG_CNTL2				= 0x0B,
	AK8963_REG_ASTC					= 0x0C,
	AK8963_REG_I2CDIS				= 0x0F,
	AK8963_REG_ASAX					= 0x10,
	AK8963_REG_ASAY					= 0x11,
	AK8963_REG_ASAZ					= 0x12
} PifAk8963Reg;

/// Measurement registers of one reading: the six data registers and the ST2 that closes them.
#define AK8963_DATA_LENGTH			7


// Register : ST1

/** @name AK8963 ST1 register
 *  @{
 */
#define AK8963_DRDY_MASK			0x01	///< Mask of the DRDY field, set once a measurement is there to read
#define AK8963_DOR_MASK				0x02	///< Mask of the DOR field, set when a measurement was missed
/** @} */


// Register : ST2

/** @name AK8963 ST2 register
 *  @{
 */
#define AK8963_HOFL_MASK			0x08	///< Mask of the HOFL field, set when the field is past the range of the device
#define AK8963_BITM_MASK			0x10	///< Mask of the BITM field, the output resolution the measurement was taken at
/** @} */


// Register : CNTL1

/** @name AK8963 CNTL1 register
 *  @{
 */
/**
 * @brief Bits 3-0 (MODE): operating mode. Every mode but power down is left through power down, which
 *        pifAk8963_SetMode() takes care of.
 */
typedef enum EnPifAk8963Mode
{
	AK8963_MODE_POWER_DOWN			= 0x00,	///< Default
	AK8963_MODE_SINGLE				= 0x01,	///< One measurement, then power down again
	AK8963_MODE_CONTINUOUS_1		= 0x02,	///< Measuring at 8Hz
	AK8963_MODE_EXT_TRIGGER			= 0x04,	///< One measurement per pulse on TRG
	AK8963_MODE_CONTINUOUS_2		= 0x06,	///< Measuring at 100Hz
	AK8963_MODE_SELF_TEST			= 0x08,	///< One measurement of the magnetic field the device makes itself
	AK8963_MODE_FUSE_ROM			= 0x0F,	///< The fuse ROM answers in place of the measurement registers

	AK8963_MODE_DEFAULT				= 0x06	///< What pifAk8963_Config() leaves the device in
} PifAk8963Mode;

/**
 * @brief Bit 4 (BIT): resolution the measurements come out at.
 */
typedef enum EnPifAk8963Bit
{
	AK8963_BIT_14					= 0 << 4,	///< Default
	AK8963_BIT_16					= 1 << 4,

	AK8963_BIT_DEFAULT				= 1 << 4	///< What pifAk8963_Config() leaves the device in
} PifAk8963Bit;

#define AK8963_MODE_MASK			0x0F	///< Use pifAk8963_SetMode to change this value.
#define AK8963_BIT_MASK				0x10	///< Use pifAk8963_SetMode to change this value.
/** @} */


// Register : CNTL2

/** @name AK8963 CNTL2 register
 *  @{
 */
#define AK8963_SRST(N)				(N)		///< Puts N into the SRST field
#define AK8963_SRST_MASK			0x01	///< Mask of the SRST field, which resets the device
/** @} */


// Register : ASTC

/** @name AK8963 ASTC register
 *  @{
 */
#define AK8963_SELF(N)				((N) << 6)	///< Puts N into the SELF field
#define AK8963_SELF_MASK			0x40		///< Mask of the SELF field, the magnetic field of the self test
/** @} */


/**
 * @brief Step of pifAk8963_ReadMagAsync().
 */
typedef enum EnPifAk8963State
{
	AK8963_STATE_IDLE,			///< Not reading
	AK8963_STATE_READ_ST1,		///< Reading the status
	AK8963_STATE_READ_DATA		///< Reading the data
} PifAk8963State;


/**
 * @class StPifAk8963
 * @brief AK8963 magnetometer.
 */
typedef struct StPifAk8963
{
	// Public Member Variable
	float scale[3];				///< Multiplier of each axis, from the fuse ROM of the device. 1 by default.

	// Read-only Member Variable
	PifId _id;					///< Instance ID
	PifDeviceReg *_p_device;	///< I2C or SPI device of the sensor
	uint8_t _asa[3];			///< Fuse ROM of the device, as it reads
	uint8_t _cntl1;				///< Mode and resolution the device was last set to
	PifAk8963State _state;		///< pifAk8963_ReadMagAsync() progress

	// Private Member Variable
	PifImuSensor *__p_imu_sensor;
	uint8_t __buffer[AK8963_DATA_LENGTH];
} PifAk8963;


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Resets the AK8963, reads the deviation of its axes out of its fuse ROM and registers it as the
 *        magnetometer of an IMU sensor. The reset holds the CPU for PIF_AK8963_RESET_DELAY_MS, and the device
 *        is left measuring at 100Hz with 16 bit resolution. Called by pifAk8963I2c_Init() and
 *        pifAk8963Spi_Init(), which put the device in _p_device first.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_imu_sensor IMU sensor the driver registers its sensors with.
 * @return TRUE on success, FALSE when a parameter is wrong or a transfer failed.
 */
BOOL pifAk8963_Config(PifAk8963 *p_owner, PifId id, PifImuSensor *p_imu_sensor);

/**
 * @brief Sets the mode and the resolution of the AK8963 and updates the magnetometer gain of the IMU sensor
 *        to the resolution. The device goes through power down on the way, as the datasheet asks, so the call
 *        holds the CPU for PIF_AK8963_MODE_DELAY_US.
 * @param p_owner Pointer to the owner instance.
 * @param mode Operating mode.
 * @param output_bit Resolution the measurements come out at.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAk8963_SetMode(PifAk8963 *p_owner, PifAk8963Mode mode, PifAk8963Bit output_bit);

/**
 * @brief Reads the raw values of the 3 axes, scaled by the deviation of the axes.
 * @param p_owner Pointer to the owner instance.
 * @param p_mag Receives the values of the 3 axes.
 * @return TRUE on success, FALSE when there is no measurement to read, the field was past the range of the
 *         device, or the transfer failed.
 */
BOOL pifAk8963_ReadMag(PifAk8963 *p_owner, int16_t *p_mag);

/**
 * @brief Reads a sample as pifAk8963_ReadMag() does, waiting for nothing. Each call moves the read one step
 *        on: it starts the ST1 read, then, if DRDY is set, the read of the six data bytes and the ST2 behind
 *        them, and hands the sample over on the call after that one finished. FALSE means no sample yet, so
 *        call again from a later release of the task rather than looping here. A sample that was not ready,
 *        one the device overflowed on, or a failed transfer, starts over at ST1.
 *        The port has to finish a transfer through its sigEndTransfer() or its act_check, and stays taken by
 *        this device while _state is not AK8963_STATE_IDLE, so pifAk8963_ReadMag() and other devices on the
 *        port fail meanwhile.
 * @param p_owner Pointer to the owner instance.
 * @param p_mag Pointer to mag, which receives X, Y and Z only when TRUE is returned.
 * @return TRUE when a new sample was stored in p_mag, otherwise FALSE.
 */
BOOL pifAk8963_ReadMagAsync(PifAk8963 *p_owner, int16_t *p_mag);

/**
 * @brief Runs the self test of the device: it measures the magnetic field its own coil makes and the reading
 *        is checked against what the datasheet says that field comes to. The device is left in the mode it
 *        was in, and nothing of the test is kept, so a failure says that the device does not measure rather
 *        than that the readings need correcting. Takes one measurement, so it holds the CPU for some ms.
 * @param p_owner Pointer to the owner instance.
 * @param p_mag Receives the values of the 3 axes of the test, scaled by the deviation of the axes. May be NULL.
 * @return TRUE when the three axes came out within their limits, FALSE when one of them did not, the device
 *         did not measure in time, or a transfer failed.
 */
BOOL pifAk8963_SelfTest(PifAk8963 *p_owner, int16_t *p_mag);

#ifdef __cplusplus
}
#endif


#endif  // PIF_AK8963_H
