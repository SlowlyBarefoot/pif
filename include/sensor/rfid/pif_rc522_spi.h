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
 * @brief Tells whether an RC522 answers on a chip select, by reading its version register.
 * @details Nothing is added to the port: the probe runs on a device of its own that is gone when it returns,
 *          so a bus whose chip is something else is left as it was found.
 * @param p_port Port the chip would be on.
 * @param p_context What the port's actions tell the chip by: its chip select pin, mostly.
 * @return TRUE when an RC522 answered, otherwise FALSE.
 */
BOOL pifRc522Spi_Detect(PifSpiPort *p_port, PifContext *p_context);

/**
 * @brief Adds the chip to the port and sets the reader up on it.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_port Port the chip is on. It must have room for one more device.
 * @param p_context What the port's actions tell the chip by: its chip select pin, mostly.
 * @param name Name the reader is logged under, or NULL.
 * @return TRUE on success, otherwise FALSE with pif_error set.
 */
BOOL pifRc522Spi_Init(PifRc522 *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_context,
		const char *name);

/**
 * @brief Takes the chip off the port and detaches the reader from it.
 * @param p_owner Pointer to the owner instance.
 * @return `TRUE` when the device was given back, otherwise `FALSE` with pif_error set to
 *         `E_INVALID_STATE` while a transfer of this device still holds the port. Nothing is torn down
 *         then, so the call can be made again once the transfer is over.
 */
BOOL pifRc522Spi_Clear(PifRc522 *p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_RC522_SPI_H
