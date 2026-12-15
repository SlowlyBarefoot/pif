// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_ak8963_spi.h
 * @brief Attaches an AK8963 on SPI: detection and initialization of a PifAk8963.
 *
 * The AK8963 has I2C pins and no SPI ones, so what answers here is a board that puts its registers on SPI: a
 * bridge of its own, or a chip the AK8963 sits behind that passes its registers on. The conversation is the
 * one every register chip on SPI has, the register address and then the data, with bit 7 of the address
 * saying read. A board that marks a read some other way sets PIF_AK8963_SPI_READ_BIT for it, and one that
 * carries no bit at all sets it to 0.
 */
#ifndef PIF_AK8963_SPI_H
#define PIF_AK8963_SPI_H


#include "communication/pif_spi.h"
#include "sensor/mag/pif_ak8963.h"


#ifndef PIF_AK8963_SPI_HZ
/// Clock the device is driven at. The AK8963 answers at 400kHz on I2C, and a bridge over it is given this
/// much here until the board says otherwise.
#define PIF_AK8963_SPI_HZ			1000000
#endif

#ifndef PIF_AK8963_SPI_READ_BIT
/// The bit of the register address that says read, as every register chip on SPI with a 7 bit address has it.
#define PIF_AK8963_SPI_READ_BIT		0x80
#endif


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tells whether an AK8963 answers on the port, by reading AK8963_WIA_CONST out of its device ID
 *        register through a temporary device.
 * @param p_port SPI port the device is on.
 * @param p_context Context handed to the port functions of the device, its chip select above all.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifAk8963Spi_Detect(PifSpiPort *p_port, PifContext *p_context);

/**
 * @brief Adds the AK8963 to the SPI port and sets it up with pifAk8963_Config(). The device is reset first,
 *        which holds the CPU for PIF_AK8963_RESET_DELAY_MS.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_port SPI port the device is on.
 * @param p_context Context handed to the port functions of the device, its chip select above all.
 * @param p_imu_sensor IMU sensor the driver registers its sensors with.
 * @return TRUE on success, FALSE when a parameter is wrong or a transfer failed.
 */
BOOL pifAk8963Spi_Init(PifAk8963 *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_context, PifImuSensor *p_imu_sensor);

/**
 * @brief Removes the device of the sensor from the port.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE on success, FALSE when the port would not let it go.
 */
BOOL pifAk8963Spi_Clear(PifAk8963 *p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_AK8963_SPI_H
