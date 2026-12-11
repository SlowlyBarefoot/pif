// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_nor_flash.h
 * @brief SPI NOR flash with the common JEDEC commands: read, page program and sector erase.
 *
 * An SPI NOR flash with the common JEDEC command set, such as the Winbond W25Q, Macronix MX25L,
 * GigaDevice GD25Q or ISSI IS25LP series.
 *
 * A byte of it can be programmed only from 1 to 0, so data goes into an area that has been erased
 * first, a 4KB sector at a time. Programming goes a 256 byte page at a time and never past the end
 * of the page, which this takes care of. That is the media littlefs is built for, which
 * pif_littlefs puts on top of this.
 *
 * Addresses are three bytes, so at most the first 16MB of a larger device are reached. Define
 * PIF_USE_NOR_FLASH_EXTENDED_ADDRESS to reach the rest. The bits above 24 of an address then go into the
 * extended address register of the device (0xC5, behind a write enable of its own), which names the 16MB bank
 * the three address bytes of every command count in, and which every device larger than 16MB has: a Winbond
 * W25Q256, a Macronix MX25L256 or MX25L512, a GigaDevice GD25Q256, an ISSI IS25LP256. The register is written
 * only when the bank changes, so a file system that stays in one costs nothing more, and a read that would
 * cross a bank boundary is split, because the device steps its own address on but never the register. A device
 * of 16MB or less leaves the register alone, so one build drives both.
 *
 * The 4-byte address commands of such devices (0x13, 0x12, 0x21) are not used instead: a command and four
 * address bytes are five bytes, and a device of a pif bus carries a command and an address of four together.
 *
 * The SPI port needs act_transfer for the commands without data, act_read and act_write for the
 * ones with data. act_read and act_write send the isize bytes of the internal address high byte
 * first, as a register address goes, and here the first of them is the command. Reads use the
 * plain read command (0x03), which most devices take up to 33 to 50MHz.
 *
 * Programming a page takes a few milliseconds at most and is waited for. Erasing a sector takes
 * tens of milliseconds and up to a few hundred, which pifNorFlash_EraseSector() waits for too,
 * holding the CPU. pifNorFlash_StartEraseSector() and pifNorFlash_CheckBusy() let a task leave the
 * device alone meanwhile instead.
 */
#ifndef PIF_NOR_FLASH_H
#define PIF_NOR_FLASH_H


#include "communication/pif_spi.h"


#ifndef PIF_NOR_FLASH_SPI_HZ
/// Clock the flash is driven at, at most. The plain read command this driver uses is good for this much on
/// nearly every serial NOR; a part or a board that will not carry it overrides the define in pif_conf.h.
#define PIF_NOR_FLASH_SPI_HZ	50000000UL
#endif


#define PIF_NOR_FLASH_PAGE_SIZE		256	///< Bytes of a program page
#define PIF_NOR_FLASH_SECTOR_SIZE	4096	///< Bytes of an erase sector

#ifdef PIF_USE_NOR_FLASH_EXTENDED_ADDRESS
/// Largest capacity the extended address register and the three address bytes under it reach, which is more
/// than the density byte of a JEDEC ID can name.
#define PIF_NOR_FLASH_MAX_CAPACITY	0x80000000UL
#else
/// Largest capacity three address bytes reach.
#define PIF_NOR_FLASH_MAX_CAPACITY	0x1000000UL
#endif

/// Bytes of one bank, which is what three address bytes reach.
#define PIF_NOR_FLASH_BANK_SIZE		0x1000000UL


/**
 * @class StPifNorFlash
 * @brief SPI NOR flash device.
 */
typedef struct StPifNorFlash
{
	// Public Member Variable
	uint16_t program_timeout;		///< Longest a page program may take, in ms. 5 by default.
	uint16_t erase_timeout;			///< Longest a sector erase may take, in ms. 500 by default.

	// Read-only Member Variable
	PifId _id;						///< Instance ID
	/// The flash on its bus, which pifSpiPort_AddDevice() handed out: &_p_device->reg for the registers,
	/// &_p_device->parent for the transfers that are one chip select of their own.
	PifSpiRegDevice *_p_device;
	uint8_t _jedec_id[3];			///< Manufacturer, memory type, capacity
	uint32_t _capacity;				///< Bytes that are reached

	// Private Member Variable
	BOOL __erasing;					///< An erase was started and has not been seen over yet
#ifdef PIF_USE_NOR_FLASH_EXTENDED_ADDRESS
	BOOL __extended;				///< The device reaches past 16MB, so the extended address register is used
	uint8_t __bank;					///< What the register holds, the address bits above 24
#endif
} PifNorFlash;


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Reads the JEDEC ID of the flash, which is how it is found.
 * @param p_owner Pointer to the flash instance.
 * @param id Object id, or `PIF_ID_AUTO` to allocate automatically.
 * @param p_port SPI port the flash is on. pifSpiPort_AddDevice() puts it there as an SDT_REG device.
 * @param capacity Size of the device in bytes, or 0 to take it from the third byte of the JEDEC
 *        ID, as 2 to the power of it, which is how most devices give it. A capacity above 16MB is
 *        cut to 16MB.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set to E_CANNOT_FOUND when nothing
 *         answers, or E_WRONG_DATA when the capacity is to be taken from an ID that does not give
 *         it in that way.
 */
BOOL pifNorFlash_Init(PifNorFlash *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_context,
		uint32_t capacity);

/**
 * @brief Takes the flash off its port.
 * @param p_owner Pointer to the flash instance.
 * @return `TRUE` when the device was given back, otherwise `FALSE` with pif_error set to
 *         `E_INVALID_STATE` while a transfer of this device still holds the port. Nothing is torn down
 *         then, so the call can be made again once the transfer is over.
 */
BOOL pifNorFlash_Clear(PifNorFlash *p_owner);

/**
 * @brief Reads bytes from any address, across pages and sectors.
 * @param p_owner Pointer to the flash instance.
 * @param addr Address to read from.
 * @param p_data Where the bytes go.
 * @param size Number of bytes.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set, to E_INVALID_STATE while an
 *         erase from pifNorFlash_StartEraseSector() is still going.
 */
BOOL pifNorFlash_Read(PifNorFlash* p_owner, uint32_t addr, uint8_t* p_data, size_t size);

/**
 * @brief Programs bytes into an erased area, a page at a time, and waits for each page. The bytes
 *        may begin and end anywhere: they are cut at the page boundaries here.
 *        Programming only clears bits, so a byte that is not erased ends up as the AND of what it
 *        was and what was programmed.
 * @param p_owner Pointer to the flash instance.
 * @param addr Address to program from.
 * @param p_data The bytes.
 * @param size Number of bytes.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set: E_ACCESS_FAILED when the device
 *         did not take the write enable, E_TIMEOUT when a page did not finish in program_timeout.
 */
BOOL pifNorFlash_Program(PifNorFlash* p_owner, uint32_t addr, const uint8_t* p_data, size_t size);

/**
 * @brief Erases the 4KB sector the address falls in, and waits for it with the CPU held.
 * @param p_owner Pointer to the flash instance.
 * @param addr Any address in the sector.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set, to E_TIMEOUT when it did not
 *         finish in erase_timeout.
 */
BOOL pifNorFlash_EraseSector(PifNorFlash* p_owner, uint32_t addr);

/**
 * @brief Starts erasing the 4KB sector the address falls in and returns without waiting. Until
 *        pifNorFlash_CheckBusy() says it is over, every other access fails with E_INVALID_STATE.
 * @param p_owner Pointer to the flash instance.
 * @param addr Any address in the sector.
 * @return `TRUE` when the erase was started, otherwise `FALSE` with pif_error set.
 */
BOOL pifNorFlash_StartEraseSector(PifNorFlash* p_owner, uint32_t addr);

/**
 * @brief Starts erasing the whole device and returns without waiting, which takes from seconds to
 *        minutes depending on its size. Until pifNorFlash_CheckBusy() says it is over, every other
 *        access fails with E_INVALID_STATE.
 * @param p_owner Pointer to the flash instance.
 * @return `TRUE` when the erase was started, otherwise `FALSE` with pif_error set.
 */
BOOL pifNorFlash_StartEraseChip(PifNorFlash* p_owner);

/**
 * @brief Asks the device whether it is still busy with an erase or a program.
 * @param p_owner Pointer to the flash instance.
 * @param p_busy Where the answer goes: TRUE while it is busy.
 * @return `TRUE` when the device was asked, otherwise `FALSE` with pif_error set.
 */
BOOL pifNorFlash_CheckBusy(PifNorFlash* p_owner, BOOL* p_busy);

#ifdef __cplusplus
}
#endif


#endif  // PIF_NOR_FLASH_H
