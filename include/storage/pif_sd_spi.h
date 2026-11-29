// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_sd_spi.h
 * @brief Attaches an SD card on SPI: the SPI mode of the card protocol behind a PifSd.
 *
 * Written from the SD Physical Layer Simplified Specification. The start-up finds what the card is: power-up
 * clocks, CMD0 (into SPI mode), CMD8 (version 2?), ACMD41 until ready, CMD58 (block addressing?), CMD16 for a
 * standard capacity card, CMD9 (capacity). SDSC version 1 and 2 and SDHC/SDXC are taken; MMC is not. Reads are
 * CMD17, or CMD18 and CMD12 for more sectors; writes CMD24, or CMD25 with the stop token. CRC is off, as SPI
 * mode starts, except for CMD0 and CMD8, which need a valid one. Nothing checks the CRC of the data either,
 * which is what SPI mode gives up next to SD mode (pif_sd_sdio).
 *
 * The card needs its chip select held low across a whole command, its answer and its data, which a PifSpiPort
 * transfer does not do. So the port gives three actions instead: act_select drives the chip select, act_transfer
 * moves bytes with the chip select left as it is, and act_set_clock, optional, switches between the start-up
 * clock (400kHz at most) and the full one (25MHz at most).
 *
 * A client uses the card through &sd_spi.parent with the pifSd_ functions, which say what the timing costs are.
 */
#ifndef PIF_SD_SPI_H
#define PIF_SD_SPI_H


#include "storage/pif_sd.h"


struct StPifSdSpi;
typedef struct StPifSdSpi PifSdSpi;

/** @brief Drives the chip select: TRUE pulls it low. */
typedef void (*PifActSdSpiSelect)(PifSdSpi *p_owner, BOOL select);

/**
 * @brief Moves size bytes in full duplex with the chip select left as it is. p_write NULL sends 0xFF bytes;
 *        p_read NULL drops what comes in.
 */
typedef void (*PifActSdSpiTransfer)(PifSdSpi *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size);

/** @brief Sets the SPI clock: FALSE 400kHz at most (start-up), TRUE the full clock (25MHz at most). */
typedef void (*PifActSdSpiSetClock)(PifSdSpi *p_owner, BOOL fast);

/**
 * @class StPifSdSpi
 * @brief SD card on SPI. parent is the PifSd a client uses.
 */
struct StPifSdSpi
{
	// Public Member Variable
	PifSd parent;					///< Card as its clients see it. Must stay the first member.

	// Private Action Function
	PifActSdSpiSelect __act_select;
	PifActSdSpiTransfer __act_transfer;
	PifActSdSpiSetClock __act_set_clock;
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Sets the instance up. No card access yet: pifSd_Start() on &p_owner->parent does that.
 * @param p_owner Pointer to the instance.
 * @param id Object id, or `PIF_ID_AUTO` to allocate automatically.
 * @param act_select Drives the chip select.
 * @param act_transfer Moves bytes.
 * @param act_set_clock Sets the clock, or NULL when the port keeps it at 400kHz or below all the time.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set to E_INVALID_PARAM.
 */
BOOL pifSdSpi_Init(PifSdSpi *p_owner, PifId id, PifActSdSpiSelect act_select, PifActSdSpiTransfer act_transfer,
		PifActSdSpiSetClock act_set_clock);

#ifdef __cplusplus
}
#endif


#endif	// PIF_SD_SPI_H
