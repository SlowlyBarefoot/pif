// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_littlefs.h
 * @brief littlefs on an SPI NOR flash, on the flash of the MCU, or on another medium of blocks.
 *
 * Puts littlefs (https://github.com/littlefs-project/littlefs, BSD-3-Clause) on a medium that is
 * read, programmed and erased in blocks of one size. littlefs keeps its files intact across a
 * power loss and spreads the wear over the medium by itself.
 *
 * littlefs is not part of pif. Add lfs.c and lfs_util.c of it to the build, put lfs.h on the
 * include path and define PIF_USE_LITTLEFS in pif_conf.h. Without PIF_USE_LITTLEFS this compiles
 * to nothing, so a build that takes every source of pif does not need littlefs.
 *
 * pifLittlefs_Init() takes an area of a medium through the three functions of a PifLittlefsOps
 * and the geometry of the area, so what carries the file system is up to the client: an SPI NOR
 * flash of pif_nor_flash, the flash of the MCU, a QSPI flash driven by the HAL of the vendor, an
 * FRAM, an SD card, or memory of the host in a test. Nothing here knows how large the medium is,
 * so the area has to lie inside it; a medium that is asked for an address it does not have
 * answers with an error, and the file system does not mount.
 *
 * On an SPI NOR flash of pif_nor_flash the three are one line each:
 *
 *     static BOOL _read(PifContext *p_context, uint32_t addr, uint8_t *p_data, size_t size)
 *         { return pifNorFlash_Read((PifNorFlash *)p_context, addr, p_data, size); }
 *     static BOOL _program(PifContext *p_context, uint32_t addr, const uint8_t *p_data, size_t size)
 *         { return pifNorFlash_Program((PifNorFlash *)p_context, addr, p_data, size); }
 *     static BOOL _erase(PifContext *p_context, uint32_t addr)
 *         { return pifNorFlash_EraseSector((PifNorFlash *)p_context, addr); }
 *
 *     static const PifLittlefsOps s_ops = { _read, _program, _erase };
 *
 *     // A sector is the block, a page is the cache, and 16 bytes is as small as a read or a
 *     // program of such a flash is worth making.
 *     pifLittlefs_Init(&g_bd, &g_flash, &s_ops, 0, g_flash._capacity, PIF_NOR_FLASH_SECTOR_SIZE,
 *             16, PIF_NOR_FLASH_PAGE_SIZE);
 *
 * What a medium has to give:
 *
 * - One erase size over the whole area, which is the block of littlefs. An MCU whose sectors
 *   differ in size, such as an STM32F4, gives an area inside the sectors of one size or none.
 * - A program size the block size is a multiple of, and a program that reaches any address that
 *   is a multiple of it. littlefs programs every unit once between two erases of its block, so a
 *   medium that refuses a second program of a unit, as flash with ECC does, is no problem.
 * - A read of any address and length. Where that costs nothing, as on memory mapped flash,
 *   cfg.read_size may be lowered to 1 before the file system is mounted.
 * - Programs and erases that are over when they return. Nothing here comes back later to ask.
 *
 * littlefs works with the CPU held: an erase of a block, up to a few hundred milliseconds, is
 * waited for inside the call that needs it. Call it from a task that may take that long, not
 * from one with a deadline.
 *
 * On the flash of the MCU itself, where the three functions are the flash driver of the vendor:
 *
 *     // STM32G4: 2KB pages, programmed a double word at a time.
 *     #define AREA_BASE	0x0803F000UL		// The last 4 pages of a 256KB device
 *     #define AREA_SIZE	(4 * 2048)
 *
 *     static BOOL _read(PifContext *p_context, uint32_t addr, uint8_t *p_data, size_t size)
 *     {
 *         memcpy(p_data, (const void *)addr, size);	// Memory mapped, so a copy is all it is
 *         return TRUE;
 *     }
 *
 *     static BOOL _program(PifContext *p_context, uint32_t addr, const uint8_t *p_data, size_t size)
 *     {
 *         uint64_t word;		// p_data comes at any alignment, a double word has to be aligned
 *         size_t i;
 *
 *         if (HAL_FLASH_Unlock() != HAL_OK) return FALSE;
 *         for (i = 0; i < size; i += 8) {
 *             memcpy(&word, p_data + i, 8);
 *             if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, addr + i, word) != HAL_OK) break;
 *         }
 *         HAL_FLASH_Lock();
 *         return i >= size;
 *     }
 *
 *     static BOOL _erase(PifContext *p_context, uint32_t addr)
 *     {
 *         FLASH_EraseInitTypeDef erase = { FLASH_TYPEERASE_PAGES, FLASH_BANK_1,
 *                 (addr - 0x08000000UL) / 2048, 1 };
 *         uint32_t page_error;
 *         HAL_StatusTypeDef rc;
 *
 *         if (HAL_FLASH_Unlock() != HAL_OK) return FALSE;
 *         rc = HAL_FLASHEx_Erase(&erase, &page_error);
 *         HAL_FLASH_Lock();
 *         return rc == HAL_OK;
 *     }
 *
 *     static const PifLittlefsOps s_ops = { _read, _program, _erase };
 *
 *     pifLittlefs_Init(&g_bd, NULL, &s_ops, AREA_BASE, AREA_SIZE, 2048, 8, 256);
 *     lfs_mount(&g_lfs, &g_bd.cfg);
 *
 * What to watch for on the flash of the MCU:
 *
 * - The area holds no code and no vector table, and the linker script keeps it free. A program
 *   that erases a page it runs from does not come back.
 * - While a page is erased, a read of the same bank stalls, so on a device of one bank the code
 *   that erases runs from RAM, or every interrupt is off until it is over. Which of the two it
 *   is the reference manual of the device says; an NXP KE06 and its like copy the command
 *   routine into RAM, an STM32 of two banks erases one bank while it runs from the other.
 * - The flash of an MCU takes some 10,000 erases of a page, a tenth of what a NOR flash takes.
 *   Lower cfg.block_cycles from the 500 of pifLittlefs_Init() to spread them sooner, and keep
 *   what is written often small.
 * - Four blocks are the least an area can be, and with few blocks littlefs spends most of them
 *   on its own bookkeeping. Eight or more leave room for files.
 */
#ifndef PIF_LITTLEFS_H
#define PIF_LITTLEFS_H


#include "core/pif.h"

#ifdef PIF_USE_LITTLEFS

#include "lfs.h"


/**
 * @class StPifLittlefsOps
 * @brief What a medium gives to carry a file system. read and program are required, erase is not.
 */
typedef struct StPifLittlefsOps
{
	/// Reads bytes from an address of the medium, any address and any number of them.
	BOOL (*read)(PifContext *p_context, uint32_t addr, uint8_t *p_data, size_t size);
	/// Programs bytes into an erased area. The address and the size are multiples of the program
	/// size, and the bytes come at any alignment.
	BOOL (*program)(PifContext *p_context, uint32_t addr, const uint8_t *p_data, size_t size);
	/// Erases the block that begins at an address, and waits for it. NULL for a medium that is
	/// written in place, such as an FRAM, an EEPROM or an SD card, where nothing is erased.
	BOOL (*erase)(PifContext *p_context, uint32_t addr);
} PifLittlefsOps;


/**
 * @class StPifLittlefs
 * @brief A littlefs block device on an area of a medium.
 */
typedef struct StPifLittlefs
{
	// Public Member Variable
	/// What lfs_format() and lfs_mount() take. The Init fills it; its sizes may be changed before
	/// the file system is mounted, the callbacks and the geometry may not.
	struct lfs_config cfg;

	// Read-only Member Variable
	PifContext *_p_context;				///< Passed to the functions of the medium, such as the device it is
	uint32_t _base;					///< Where the area begins in the medium
	uint32_t _size;					///< Size of the area

	// Private Member Variable
	const PifLittlefsOps *__p_ops;
} PifLittlefs;


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Describes an area of a medium to littlefs. One block is one erase unit. The rest of the
 *        configuration is what suits flash: a lookahead of 32 bytes (256 blocks) and wear
 *        levelling every 500 erases of a block, both of which may be changed in cfg before the
 *        file system is mounted. The caches are allocated by littlefs when it is mounted, unless
 *        buffers are given in cfg before that.
 * @param p_owner Pointer to the instance.
 * @param p_context Passed to every function of the medium, such as the device it is.
 * @param p_ops Functions of the medium. They must stay valid while the file system is used.
 * @param base Where the area begins, a multiple of the block size. It is what the functions of
 *        the medium are given, so on memory mapped flash it carries the address of the flash.
 * @param size Size of the area, a multiple of the block size and at least four blocks.
 * @param block_size Erase unit of the medium, or any multiple of the program size where nothing
 *        is erased.
 * @param program_size Program unit of the medium, which the block size is a multiple of. It is
 *        taken as the read unit as well; lower cfg.read_size afterwards where a read costs
 *        nothing.
 * @param cache_size Bytes littlefs reads and programs at a time, a multiple of the program size
 *        that divides the block size, or 0 for the program size. The page of the medium, where it
 *        has one, is a good choice. Two caches of it and one more for each open file are
 *        allocated when the file system is mounted.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set to E_INVALID_PARAM.
 */
BOOL pifLittlefs_Init(PifLittlefs *p_owner, PifContext *p_context, const PifLittlefsOps *p_ops, uint32_t base,
		uint32_t size, uint32_t block_size, uint16_t program_size, uint16_t cache_size);

#ifdef __cplusplus
}
#endif

#endif  // PIF_USE_LITTLEFS


#endif  // PIF_LITTLEFS_H
