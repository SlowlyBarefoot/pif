// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_gy91.h
 * @brief GY-91 module: an MPU of the 6500 family and a BMP280 on one bus, I2C or SPI.
 *
 * The board is sold with one of three chips on it, and which one it is decides whether there is a
 * magnetometer at all: an MPU-9250 or an MPU-9255 carries an AK8963 inside the package, an MPU-6500 does not.
 * PifGy91Param.imu names the chip, or leaves it at GY91_IMU_AUTO and the driver reads WHO_AM_I to find out.
 *
 * The AK8963 is not on the bus of the host: it sits on the auxiliary I2C bus of the MPU, whichever bus the
 * host itself speaks. pif_mpu6500_aux hands the AK8963 driver a device of its own on that bus, which is what
 * sets the magnetometer up, and slave 0 of the same master is then left reading its measurement registers
 * into the external sensor registers of the MPU once per sample. pifGy91_ReadMag() reads them from there,
 * one transfer on the host bus, and that is the read the IMU sensor is given.
 *
 * pif_gy91_i2c and pif_gy91_spi attach the board.
 */
#ifndef PIF_GY91_H
#define PIF_GY91_H


#include "sensor/baro/pif_bmp280.h"
#include "sensor/imu/pif_mpu6500_aux.h"
#include "sensor/mag/pif_ak8963.h"


/// What slave 0 of the auxiliary master reads of the AK8963 every sample: ST1, the six measurement
/// registers, and the ST2 that has to be read to let the next measurement through.
#define GY91_MAG_LENGTH			8


/**
 * @brief The chip the board was built with. The values are the ones its WHO_AM_I register reads.
 */
typedef enum EnPifGy91Imu
{
	GY91_IMU_AUTO		= 0x00,	///< Read WHO_AM_I and go by what it says
	GY91_IMU_MPU6500	= 0x70,	///< Gyroscope and accelerometer, no magnetometer
	GY91_IMU_MPU9250	= 0x71,	///< With an AK8963 on the auxiliary bus
	GY91_IMU_MPU9255	= 0x73	///< With an AK8963 on the auxiliary bus
} PifGy91Imu;


/**
 * @class StPifGy91Param
 * @brief Settings of the chips of a GY-91. Every field left at 0 is a default, so a parameter block cleared
 *        to zero asks for what the drivers set up on their own.
 */
typedef struct StPifGy91Param
{
	PifGy91Imu imu;								///< The chip on the board, or GY91_IMU_AUTO to find it out

	uint8_t mpu6500_smplrt_div;					///< Divider of the sample rate of the MPU
	PifMpu6500DlpfCfg mpu6500_dlpf_cfg;			///< Low pass filter of the gyro
	PifMpu6500GyroFsSel mpu6500_gyro_fs_sel;	///< Gyro range
	PifMpu6500AccelFsSel mpu6500_accel_fs_sel;	///< Accelerometer range
	PifMpu6500I2cMstClk mpu6500_i2c_mst_clk;	///< Clock of the auxiliary I2C master the AK8963 is behind

	/// Mode of the AK8963. AK8963_MODE_POWER_DOWN, which is 0, leaves it measuring at 100Hz as its own
	/// setup left it. Only a mode that measures by itself keeps the external sensor registers fresh.
	PifAk8963Mode ak8963_mode;
	PifAk8963Bit ak8963_output_bit;				///< Resolution of the AK8963, used only when ak8963_mode is given

	uint8_t bmp280_osrs_p;						///< Pressure oversampling of the BMP280. 0 leaves what its setup chose.
	uint8_t bmp280_osrs_t;						///< Temperature oversampling of the BMP280. 0 leaves what its setup chose.
	uint16_t bmp280_read_period;				///< Period in ms of the BMP280 readings
	/// Gets the readings of the BMP280. NULL adds no reading task, and the barometer is then read by hand
	/// with pifBmp280_ReadBarometric().
	PifEvtBaroRead bmp280_evt_read;
} PifGy91Param;

/**
 * @class StPifGy91
 * @brief GY-91 module.
 */
typedef struct StPifGy91
{
	// Public Member Variable

	// Read-only Member Variable
	PifId _id;			///< Instance ID
	PifGy91Imu _imu;	///< The chip that answered, or the one the parameters named
	uint8_t _who_am_i;	///< What its WHO_AM_I register read
	PifMpu6500 _mpu;	///< Gyroscope and accelerometer
	PifMpu6500Aux _aux;	///< The AK8963 on the auxiliary bus of the MPU, as a device of its own
	PifAk8963 _ak8963;	///< Magnetometer, on an MPU-9250 or an MPU-9255 only
	PifBmp280 _bmp280;	///< Barometer, when one was attached

	// Private Member Variable
	PifImuSensor *__p_imu_sensor;
} PifGy91;


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tells whether a WHO_AM_I value is one of the chips the board is built with.
 * @param who_am_i Value of the WHO_AM_I register.
 * @return TRUE when it is one of them, FALSE otherwise.
 */
BOOL pifGy91_IsImu(uint8_t who_am_i);

/**
 * @brief Sets the chips of a GY-91 up and registers them with an IMU sensor. Called by pifGy91I2c_Init() and
 *        pifGy91Spi_Init(), which attach the MPU and the BMP280 to their port first.
 *
 *        The magnetometer is set up only on a chip that has one, through the auxiliary I2C master of the
 *        MPU, and slave 0 of that master is then left reading it once per sample. The barometer is set up
 *        only when one was attached.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_param Settings of the chips, or NULL for their defaults.
 * @param p_imu_sensor IMU sensor the driver registers its sensors with.
 * @return TRUE on success, FALSE when a parameter is wrong, the chip is not one of the three, or a transfer
 *         failed.
 */
BOOL pifGy91_Config(PifGy91 *p_owner, PifId id, PifGy91Param *p_param, PifImuSensor *p_imu_sensor);

/**
 * @brief Tells whether the board has a magnetometer, which an MPU-6500 has not.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE when it has one, FALSE otherwise.
 */
BOOL pifGy91_HasMag(PifGy91 *p_owner);

/**
 * @brief Takes the magnetometer back out of the IMU sensor and forgets the way to it through the MPU.
 *        Called by pifGy91I2c_Clear() and pifGy91Spi_Clear(), which remove the chips from their port.
 * @param p_owner Pointer to the owner instance.
 */
void pifGy91_Detach(PifGy91 *p_owner);

/**
 * @brief Reads the magnetometer out of the external sensor registers the auxiliary master keeps it in,
 *        scaled by the deviation of its axes. It is the read function the IMU sensor is given.
 * @param p_owner Pointer to the owner instance.
 * @param p_mag Receives the values of the 3 axes.
 * @return TRUE on success, FALSE when there is no magnetometer, no new measurement, one the device
 *         overflowed on, or the transfer failed.
 */
BOOL pifGy91_ReadMag(PifGy91 *p_owner, int16_t *p_mag);

#ifdef __cplusplus
}
#endif


#endif  // PIF_GY91_H
