// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_ak8963_i2c.h
 * @brief Attaches an AK8963 on I2C: detection and initialization of a PifAk8963.
 */
#ifndef PIF_AK8963_I2C_H
#define PIF_AK8963_I2C_H


#include "communication/pif_i2c.h"
#include "sensor/mag/pif_ak8963.h"


#define AK8963_I2C_ADDR(N)			(0x0C + (N))	///< I2C address, with CAD1 and CAD0 as a two bit number (0 to 3). 0 inside an MPU-9250.


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tells whether an AK8963 answers at addr, by reading AK8963_WIA_CONST out of its device ID register
 *        through a temporary device.
 * @param p_i2c I2C port the device is on.
 * @param addr Device address on the bus.
 * @param p_context Context handed to the port functions of the device.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAk8963I2c_Detect(PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context);

/**
 * @brief Adds the AK8963 at addr to the I2C port and sets it up with pifAk8963_Config(). The device is reset
 *        first, which holds the CPU for PIF_AK8963_RESET_DELAY_MS.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_i2c I2C port the device is on.
 * @param addr Device address on the bus.
 * @param p_context Context handed to the port functions of the device.
 * @param p_imu_sensor IMU sensor the driver registers its sensors with.
 * @return TRUE on success, FALSE when a parameter is wrong or a transfer failed.
 */
BOOL pifAk8963I2c_Init(PifAk8963 *p_owner, PifId id, PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context, PifImuSensor *p_imu_sensor);

/**
 * @brief Removes the device of the sensor from the port.
 * @param p_owner Pointer to the owner instance.
 */
void pifAk8963I2c_Clear(PifAk8963 *p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_AK8963_I2C_H
