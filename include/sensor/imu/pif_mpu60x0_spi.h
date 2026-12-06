// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_mpu60x0_spi.h
 * @brief Attaches an MPU-6000 on SPI: detection and initialization of a PifMpu60x0.
 */
#ifndef PIF_MPU60X0_SPI_H
#define PIF_MPU60X0_SPI_H


#include "sensor/imu/pif_mpu60x0.h"


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tells whether a MPU-6000/6050 answers on the port, by reading its ID register through a temporary device. Only the MPU-6000 has a SPI interface, so
 *        besides WHO_AM_I the product ID has to be one of its known revisions.
 * @param p_spi SPI port the device is on.
 * @param p_context Context handed to the port functions of the device.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifMpu60x0Spi_Detect(PifSpiPort *p_spi, PifContext *p_context);

/**
 * @brief Adds the MPU-6000/6050 to the SPI port and sets it up. The chip is reset first, with
 *        DEVICE_RESET and then SIGNAL_PATH_RESET as the datasheet asks for on SPI, which holds the
 *        CPU for 200ms, and the I2C interface is disabled (I2C_IF_DIS). The port's act_read must
 *        set bit 7 of the register address, which the chip takes as the read flag.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_spi SPI port the device is on.
 * @param p_context Context handed to the port functions of the device.
 * @param p_imu_sensor IMU sensor the driver registers its sensors with.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifMpu60x0Spi_Init(PifMpu60x0 *p_owner, PifId id, PifSpiPort *p_spi, PifContext *p_context, PifImuSensor *p_imu_sensor);

/**
 * @brief Removes the device of the sensor from the port.
 * @param p_owner Pointer to the owner instance.
 */
void pifMpu60x0Spi_Clear(PifMpu60x0* p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_MPU60X0_SPI_H
