// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_rc522_spi.h
 * @brief Attaches an MFRC522 on SPI: detection and initialization of a PifRc522.
 *
 * The chip wants mode 0 and at most 10MHz, and its address byte is not an ordinary register address:
 * the register goes in bits 6-1 and bit 7 says read. A read of several bytes repeats that byte for
 * every byte it wants, so this module makes every access with pifSpiDevice_Transfer() and the port
 * needs act_transfer. The RC522 board ties its EA pin low, which is what puts the chip on SPI.
 */
#ifndef PIF_RC522_SPI_H
#define PIF_RC522_SPI_H


#include "communication/pif_spi.h"
#include "sensor/rfid/pif_rc522.h"


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tells whether an MFRC522 answers on the port, by reading its version register through a
 *        temporary device. A board that is not there reads back all ones or all zeroes.
 * @param p_spi SPI port the device is on.
 * @param p_context Context handed to the port functions of the device.
 * @return TRUE when one answered, FALSE otherwise.
 */
BOOL pifRc522Spi_Detect(PifSpiPort *p_spi, PifContext *p_context);

/**
 * @brief Adds the MFRC522 to the SPI port and sets it up with pifRc522_Config().
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_spi SPI port the device is on.
 * @param p_context Context handed to the port functions of the device.
 * @param name Name of the detect task. If NULL, "RC522" is used.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522Spi_Init(PifRc522 *p_owner, PifId id, PifSpiPort *p_spi, PifContext *p_context, const char *name);

/**
 * @brief Removes the detect task and the device of the reader from the port.
 * @param p_owner Pointer to the owner instance.
 */
void pifRc522Spi_Clear(PifRc522 *p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_RC522_SPI_H
