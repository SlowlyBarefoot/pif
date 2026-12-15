// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_gy91_i2c.h
 * @brief Attaches a GY-91 on I2C: detection and initialization of a PifGy91.
 */
#ifndef PIF_GY91_I2C_H
#define PIF_GY91_I2C_H


#include "communication/pif_i2c.h"
#include "sensor/baro/pif_bmp280_i2c.h"
#include "sensor/imu/pif_gy91.h"
#include "sensor/imu/pif_mpu6500_i2c.h"


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tells whether the MPU of a GY-91 answers at addr, by reading its WHO_AM_I register through a
 *        temporary device and seeing one of the three chips the board is built with. The AK8963 behind it
 *        cannot be reached before the MPU is set up, so it is not part of this.
 * @param p_i2c I2C port the board is on.
 * @param addr Address of the MPU on the bus, MPU6500_I2C_ADDR(0) on a board with AD0 low.
 * @param p_context Context handed to the port functions of the device.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifGy91I2c_Detect(PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context);

/**
 * @brief Adds the chips of a GY-91 to the I2C port and sets them up with pifGy91_Config(). The MPU is reset
 *        first, which holds the CPU for 100ms.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_i2c I2C port the board is on.
 * @param imu_addr Address of the MPU, MPU6500_I2C_ADDR(0) on a board with AD0 low.
 * @param baro_addr Address of the BMP280, BMP280_I2C_ADDR(0) on a board with SDO low. 0 leaves the
 *        barometer alone.
 * @param p_context Context handed to the port functions of the devices.
 * @param p_param Settings of the chips, or NULL for their defaults.
 * @param p_imu_sensor IMU sensor the driver registers its sensors with.
 * @return TRUE on success, FALSE when a parameter is wrong or a transfer failed.
 */
BOOL pifGy91I2c_Init(PifGy91 *p_owner, PifId id, PifI2cPort *p_i2c, uint8_t imu_addr, uint8_t baro_addr,
		PifContext *p_context, PifGy91Param *p_param, PifImuSensor *p_imu_sensor);

/**
 * @brief Removes the devices of the board from the port.
 * @param p_owner Pointer to the owner instance.
 */
void pifGy91I2c_Clear(PifGy91 *p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_GY91_I2C_H
