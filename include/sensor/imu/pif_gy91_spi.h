// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_gy91_spi.h
 * @brief Attaches a GY-91 on SPI: detection and initialization of a PifGy91.
 *
 * The board brings out a chip select of its own for each chip, NCS for the MPU and CSB for the BMP280, so
 * each is given the context its port needs for its own select.
 *
 * The magnetometer is reached over SPI as well: it answers on the auxiliary I2C bus of the MPU, which the
 * MPU drives itself, and nothing of it is on the bus of the host.
 */
#ifndef PIF_GY91_SPI_H
#define PIF_GY91_SPI_H


#include "communication/pif_spi.h"
#include "sensor/baro/pif_bmp280_spi.h"
#include "sensor/imu/pif_gy91.h"
#include "sensor/imu/pif_mpu6500_spi.h"


#ifndef PIF_GY91_SPI_INIT_HZ
/// All the MPU takes while its configuration registers are read or written, which is what a probe and the
/// whole of initialization do.
#define PIF_GY91_SPI_INIT_HZ	1000000
#endif

#ifndef PIF_GY91_SPI_HZ
/// What it takes once it is up, for the sensor and interrupt registers the driver reads from then on, the
/// external sensor registers the magnetometer arrives in among them.
#define PIF_GY91_SPI_HZ			20000000
#endif


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tells whether the MPU of a GY-91 answers on the port, by reading its WHO_AM_I register through a
 *        temporary device and seeing one of the three chips the board is built with.
 * @param p_port SPI port the board is on.
 * @param p_context Context handed to the port functions of the device, the chip select of the MPU above all.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifGy91Spi_Detect(PifSpiPort *p_port, PifContext *p_context);

/**
 * @brief Adds the chips of a GY-91 to the SPI port and sets them up with pifGy91_Config(). The MPU is reset
 *        first, which holds the CPU for 200ms.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_port SPI port the board is on.
 * @param p_imu_context Context of the MPU, its chip select above all.
 * @param p_baro_context Context of the BMP280, its own chip select. NULL leaves the barometer alone.
 * @param p_param Settings of the chips, or NULL for their defaults.
 * @param p_imu_sensor IMU sensor the driver registers its sensors with.
 * @return TRUE on success, FALSE when a parameter is wrong or a transfer failed.
 */
BOOL pifGy91Spi_Init(PifGy91 *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_imu_context,
		PifContext *p_baro_context, PifGy91Param *p_param, PifImuSensor *p_imu_sensor);

/**
 * @brief Removes the devices of the board from the port.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE on success, FALSE when the port would not let one of them go.
 */
BOOL pifGy91Spi_Clear(PifGy91 *p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_GY91_SPI_H
