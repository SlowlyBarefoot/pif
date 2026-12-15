// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_mpu6500_spi.h
 * @brief Attaches an MPU-6500 on SPI: detection and initialization of a PifMpu6500.
 *
 * The chip select is the driver's from Init() to Clear(), so the board hands over the port and the context
 * its actions tell the chip by, and nothing else. What the chip wants of the bus -- its clock, the bit that
 * marks a read -- is the chip's own and is set here.
 */
#ifndef PIF_MPU6500_SPI_H
#define PIF_MPU6500_SPI_H


#include "communication/pif_spi.h"
#include "sensor/imu/pif_mpu6500.h"


/// The chip tells a read from a write by bit 7 of the register address, as every MEMS sensor with a 7-bit
/// address does. It is the chip's own, so it is set here and not left to the board.
#define MPU6500_SPI_READ_BIT	0x80


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tells whether an MPU-6500 answers on a chip select, by reading its ID register.
 * @details Nothing is added to the port: the probe runs on a device of its own that is gone when it returns,
 *          so a bus whose chip is something else is left as it was found.
 * @param p_port Port the chip would be on.
 * @param p_context What the port's actions tell the chip by: its chip select pin, mostly.
 * @return TRUE when an MPU-6500 answered, otherwise FALSE.
 */
BOOL pifMpu6500Spi_Detect(PifSpiPort *p_port, PifContext *p_context);

/**
 * @brief Adds the chip to the port, resets it and sets the sensor up on it.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_port Port the chip is on. It must have room for one more device.
 * @param p_context What the port's actions tell the chip by: its chip select pin, mostly.
 * @param p_imu_sensor IMU sensor the driver registers its sensors with.
 * @return TRUE on success, otherwise FALSE with pif_error set.
 */
BOOL pifMpu6500Spi_Init(PifMpu6500 *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_context,
		PifImuSensor *p_imu_sensor);

/**
 * @brief Takes the chip off the port and detaches the sensor from it.
 * @param p_owner Pointer to the owner instance.
 * @return `TRUE` when the device was given back, otherwise `FALSE` with pif_error set to
 *         `E_INVALID_STATE` while a transfer of this device still holds the port. Nothing is torn down
 *         then, so the call can be made again once the transfer is over.
 */
BOOL pifMpu6500Spi_Clear(PifMpu6500 *p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_MPU6500_SPI_H
