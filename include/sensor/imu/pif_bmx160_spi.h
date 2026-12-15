// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_bmx160_spi.h
 * @brief Attaches a BMX160 on SPI: detection and initialization of a PifBmx160.
 *
 * The chip select is the driver's from Init() to Clear(), so the board hands over the port and the context
 * its actions tell the chip by, and nothing else. What the chip wants of the bus -- its clock, the bit that
 * marks a read -- is the chip's own and is set here.
 *
 * The chip comes up on I2C and switches to SPI on the rising edge of CSB that ends the first read, so the
 * first read of either call below is thrown away.
 */
#ifndef PIF_BMX160_SPI_H
#define PIF_BMX160_SPI_H


#include "communication/pif_spi.h"
#include "sensor/imu/pif_bmx160.h"


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tells whether a BMX160 answers on a chip select, by reading its CHIP_ID register.
 * @details Nothing is added to the port: the probe runs on a device of its own that is gone when it returns,
 *          so a bus whose chip is something else is left as it was found.
 * @param p_port Port the chip would be on.
 * @param p_context What the port's actions tell the chip by: its chip select pin, mostly.
 * @return TRUE when a BMX160 answered, otherwise FALSE.
 */
BOOL pifBmx160Spi_Detect(PifSpiPort *p_port, PifContext *p_context);

/**
 * @brief Adds the chip to the port and sets the sensor up on it.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_port Port the chip is on. It must have room for one more device.
 * @param p_context What the port's actions tell the chip by: its chip select pin, mostly.
 * @param p_imu_sensor IMU sensor the driver registers its sensors with.
 * @return TRUE on success, otherwise FALSE with pif_error set.
 */
BOOL pifBmx160Spi_Init(PifBmx160 *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_context,
		PifImuSensor *p_imu_sensor);

/**
 * @brief Takes the chip off the port and the sensors out of the IMU sensor.
 * @param p_owner Pointer to the owner instance.
 * @return `TRUE` when the device was given back, otherwise `FALSE` with pif_error set to
 *         `E_INVALID_STATE` while a transfer of this device still holds the port. Nothing is torn down
 *         then, so the call can be made again once the transfer is over.
 */
BOOL pifBmx160Spi_Clear(PifBmx160 *p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_BMX160_SPI_H
