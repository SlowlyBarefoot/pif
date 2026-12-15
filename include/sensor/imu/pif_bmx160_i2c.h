// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_bmx160_i2c.h
 * @brief Attaches a BMX160 on I2C: detection and initialization of a PifBmx160.
 */
#ifndef PIF_BMX160_I2C_H
#define PIF_BMX160_I2C_H


#include "communication/pif_i2c.h"
#include "sensor/imu/pif_bmx160.h"


#define BMX160_I2C_ADDR(N)			(0x68 + (N))	///< I2C address with SDO on GND (0) or VDDIO (1)


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tells whether a BMX160 answers at addr, by reading its CHIP_ID register through a temporary device.
 * @param p_i2c I2C port the device is on.
 * @param addr Device address on the bus, BMX160_I2C_ADDR(0) with SDO low.
 * @param p_context Context handed to the port functions of the device.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmx160I2c_Detect(PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context);

/**
 * @brief Adds the BMX160 at addr to the I2C port and sets it up. The chip is reset first, which holds the
 *        CPU for some 100ms.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_i2c I2C port the device is on.
 * @param addr Device address on the bus, BMX160_I2C_ADDR(0) with SDO low.
 * @param p_context Context handed to the port functions of the device.
 * @param p_imu_sensor IMU sensor the driver registers its sensors with.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmx160I2c_Init(PifBmx160 *p_owner, PifId id, PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context,
		PifImuSensor *p_imu_sensor);

/**
 * @brief Takes the sensors out of the IMU sensor and removes the device from the port.
 * @param p_owner Pointer to the owner instance.
 */
void pifBmx160I2c_Clear(PifBmx160 *p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_BMX160_I2C_H
