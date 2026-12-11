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
 * ---- the bus underneath ----
 *
 * The wires are a PifSpiDevice on a PifSpiPort (pif_spi); this module holds no actions of its own. The card
 * needs its chip select low across a whole command, its answer and its data, and needs bytes clocked with
 * nothing selected at all to wake up, so every operation takes the port with pifSpiDevice_Take() and gives it
 * back with pifSpiDevice_Give() when it is done. Anything else on the same bus is refused meanwhile with
 * E_INVALID_STATE rather than cutting in, and a card that cannot have the port at that moment answers the
 * same way.
 *
 * The clock is two public values: start_hz while the card comes up, hz once it is running. The module writes
 * them into the device at the two moments they change, and the port makes what it can of them.
 *
 * ---- writing without waiting ----
 *
 * pifSd_StartWrite() is one CMD24 and its sector, and then the chip select is let go without waiting, so the
 * card stores the sector while the bus is free for anything else wired to it. pifSd_IsBusy() is one 0xFF with
 * the chip select low, which the card holds down until it is done. CMD25 is not used by either. Its stop token
 * has to follow its blocks with nothing of another device in between, and a card is nowhere promised to hold a
 * multiple block write open across a chip select that went high, so there would be no safe place to leave off.
 * A card takes the run of blocks of one CMD25 faster than the same sectors one CMD24 at a time, which is what
 * pifSd_Write() is still there for.
 *
 * A client uses the card through &sd_spi.parent with the pifSd_ functions, which say what the timing costs are.
 */
#ifndef PIF_SD_SPI_H
#define PIF_SD_SPI_H


#include "communication/pif_spi.h"
#include "storage/pif_sd.h"


#define PIF_SD_SPI_START_HZ		400000UL	///< Clock a card is started at, at most by the specification
#define PIF_SD_SPI_HZ			25000000UL	///< Clock a card runs at, at most in SPI mode


struct StPifSdSpi;
typedef struct StPifSdSpi PifSdSpi;

/**
 * @class StPifSdSpi
 * @brief SD card on SPI. parent is the PifSd a client uses.
 */
struct StPifSdSpi
{
	// Public Member Variable
	PifSd parent;					///< Card as its clients see it. Must stay the first member.
	/// Clock while the card starts, PIF_SD_SPI_START_HZ by default. The specification allows no more.
	uint32_t start_hz;
	/// Clock once the card is up, PIF_SD_SPI_HZ by default. Lower it for a board whose wiring will not carry
	/// it; a port that cannot make it goes as close below as it can anyway.
	uint32_t hz;

	// Private Member Variable
	PifSpiDevice *__p_device;
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Adds the card to its SPI port and sets the instance up. No card access yet: pifSd_Start() on
 *        &p_owner->parent does that.
 * @details The chip select is the card's from here until Clear(). Both clocks are this module's -- start_hz
 *          while the card comes up, hz once it is running -- so none is asked of the caller; lower hz
 *          afterwards for a board whose wiring will not carry 25MHz.
 * @param p_owner Pointer to the instance.
 * @param id Object id, or `PIF_ID_AUTO` to allocate automatically.
 * @param p_port Port the card is on. It must have room for one more device.
 * @param p_context What the port's actions tell the card by: its chip select pin, mostly.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set.
 */
BOOL pifSdSpi_Init(PifSdSpi *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_context);

/**
 * @brief Takes the card off its port.
 * @details Call it after pifSd_Stop(), with nothing of the card running: a device that holds the port is not
 *          removed, and the instance keeps it then.
 * @param p_owner Pointer to the instance.
 * @return `TRUE` when the device was given back, otherwise `FALSE` with pif_error set to `E_INVALID_STATE`
 *         while it still holds the port.
 */
BOOL pifSdSpi_Clear(PifSdSpi *p_owner);

#ifdef __cplusplus
}
#endif


#endif	// PIF_SD_SPI_H
