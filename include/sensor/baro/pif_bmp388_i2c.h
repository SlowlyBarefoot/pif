// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_bmp388_i2c.h
 * @brief Attaches a BMP388 on I2C: detection and initialization of a PifBmp388.
 */
#ifndef PIF_BMP388_I2C_H
#define PIF_BMP388_I2C_H


#include "communication/pif_i2c.h"
#include "sensor/baro/pif_bmp388.h"


#define BMP388_I2C_ADDR(N)		(0x76 + (N))	///< I2C address with SDO on GND (0) or VDDIO (1)


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tells whether a BMP388 answers at addr, by reading its CHIP_ID register through a temporary device.
 * @param p_i2c I2C port the device is on.
 * @param addr Device address on the bus, BMP388_I2C_ADDR(0) with SDO low.
 * @param p_context Context handed to the port functions of the device.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmp388I2c_Detect(PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context);

/**
 * @brief Adds the BMP388 at addr to the I2C port and sets it up.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_i2c I2C port the device is on.
 * @param addr Device address on the bus, BMP388_I2C_ADDR(0) with SDO low.
 * @param p_context Context handed to the port functions of the device.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifBmp388I2c_Init(PifBmp388 *p_owner, PifId id, PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context);

/**
 * @brief Removes the task of the sensor, if any, and its device from the port.
 * @param p_owner Pointer to the owner instance.
 */
void pifBmp388I2c_Clear(PifBmp388 *p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_BMP388_I2C_H
