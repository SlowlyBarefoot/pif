// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_sen0252.h
 * @brief SEN0252 module: a BMX160 and a BMP388 on one I2C bus.
 *
 * DFRobot sells the board as a 10 DOF module: nine axes in the BMX160 -- gyroscope, accelerometer and the
 * BMM150 magnetometer die in the same package -- and pressure and temperature in the BMP388. It brings out
 * an I2C interface and nothing else, so there is one Init() here rather than an _i2c and an _spi pair, as
 * with a GY-86.
 *
 * Two devices on the bus and no auxiliary bus behind either of them is the whole of the wiring: the
 * magnetometer is in the register map of the BMX160, which reads its die by itself, so pif_bmx160 registers
 * all three sensors with the IMU sensor and this file adds nothing to the reading of them. That is what a
 * GY-86 or a GY-91 needs an extra read function and a slave of an auxiliary master for.
 */
#ifndef PIF_SEN0252_H
#define PIF_SEN0252_H


#include "communication/pif_i2c.h"
#include "sensor/baro/pif_bmp388_i2c.h"
#include "sensor/imu/pif_bmx160_i2c.h"


/**
 * @class StPifSen0252Param
 * @brief Settings of the chips of a SEN0252. Every field left at 0 is a default, so a parameter block
 *        cleared to zero asks for what the drivers set up on their own.
 */
typedef struct StPifSen0252Param
{
	PifBmx160AccOdr bmx160_acc_odr;		///< Output rate of the accelerometer. 0 leaves what its setup chose.
	PifBmx160AccBwp bmx160_acc_bwp;		///< Filter of the accelerometer, used only when bmx160_acc_odr is given
	/// Range of the accelerometer. 0 is not one of the settings of the chip and leaves the range as it is.
	PifBmx160AccRange bmx160_acc_range;

	PifBmx160GyrOdr bmx160_gyr_odr;		///< Output rate of the gyroscope. 0 leaves what its setup chose.
	PifBmx160GyrBwp bmx160_gyr_bwp;		///< Filter of the gyroscope, used only when bmx160_gyr_odr is given
	/// Range of the gyroscope. 0 is BMX160_GYR_RANGE_2000DPS, which is also what the chip comes up in.
	PifBmx160GyrRange bmx160_gyr_range;

	/// Rate at which the BMX160 reads its magnetometer die. 0 leaves the 100Hz its setup chose.
	PifBmx160MagOdr bmx160_mag_odr;

	uint8_t bmp388_osr_p;				///< Pressure oversampling of the BMP388. 0 leaves what its setup chose.
	uint8_t bmp388_osr_t;				///< Temperature oversampling of the BMP388, used with bmp388_osr_p
	PifBmp388Filter bmp388_filter;		///< IIR filter of the BMP388. 0 turns it off, as the chip comes up.
	uint16_t bmp388_read_period;		///< Period in ms of the BMP388 readings
	/// Gets the readings of the BMP388. NULL adds no reading task, and the barometer is then read by hand
	/// with pifBmp388_ReadBarometric().
	PifEvtBaroRead bmp388_evt_read;
} PifSen0252Param;

/**
 * @class StPifSen0252
 * @brief SEN0252 module.
 */
typedef struct StPifSen0252
{
	// Public Member Variable

	// Read-only Member Variable
	PifId _id;				///< Instance ID
	PifBmx160 _bmx160;		///< Gyroscope, accelerometer and magnetometer
	PifBmp388 _bmp388;		///< Barometer, when one was attached
} PifSen0252;


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tells whether the BMX160 of a SEN0252 answers at addr, by reading its CHIP_ID register through a
 *        temporary device. The barometer is a device of its own and is not part of this: a module whose
 *        BMP388 is silent still flies on its gyroscope.
 * @param p_i2c I2C port the board is on.
 * @param addr Address of the BMX160 on the bus, BMX160_I2C_ADDR(0) on a board with SDO low.
 * @param p_context Context handed to the port functions of the device.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifSen0252_Detect(PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context);

/**
 * @brief Adds the chips of a SEN0252 to the I2C port, sets them up from one parameter block and registers
 *        their sensors with an IMU sensor. The BMX160 is reset first, which holds the CPU for some 100ms.
 *
 *        The barometer is set up only when baro_addr is given, and its reading task is added only when the
 *        parameters carry an evt_read. The task is left stopped and unnamed, so that a board can name it
 *        after a row of its own table and start it with its other tasks.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_i2c I2C port the board is on.
 * @param imu_addr Address of the BMX160, BMX160_I2C_ADDR(0) on a board with SDO low.
 * @param baro_addr Address of the BMP388, BMP388_I2C_ADDR(1) on a board with SDO high. 0 leaves the
 *        barometer alone.
 * @param p_context Context handed to the port functions of the devices.
 * @param p_param Settings of the chips, or NULL for their defaults.
 * @param p_imu_sensor IMU sensor the driver registers its sensors with.
 * @return TRUE on success, FALSE when a parameter is wrong, the BMX160 is not there or a transfer failed.
 */
BOOL pifSen0252_Init(PifSen0252 *p_owner, PifId id, PifI2cPort *p_i2c, uint8_t imu_addr, uint8_t baro_addr,
		PifContext *p_context, PifSen0252Param *p_param, PifImuSensor *p_imu_sensor);

/**
 * @brief Tells whether the magnetometer die of the BMX160 answered and was set up.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE when the module has a working compass, FALSE otherwise.
 */
BOOL pifSen0252_HasMag(PifSen0252 *p_owner);

/**
 * @brief Removes the devices of the board from the port, and the task of the barometer with them.
 * @param p_owner Pointer to the owner instance.
 */
void pifSen0252_Clear(PifSen0252 *p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_SEN0252_H
