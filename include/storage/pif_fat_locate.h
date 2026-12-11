// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_fat_locate.h
 * @brief Finds where a file lies on a FAT16 or FAT32 card, so that its sectors can be used as a plain area.
 *
 * Firmware that keeps a lot of data on an SD card -- a log, a black box, a sound bank, a firmware image --
 * wants two things at once: the card to stay a card, so that the data can be taken off it on any PC by
 * dragging a file, and no file system in the firmware, which on a small MCU costs more flash, RAM and risk
 * than the data handling itself. This gives both, and writes nothing of the file system ever.
 *
 * A PC prepares the card once: format it, and put a file of the final size on it. What is in the file does
 * not matter, as the firmware writes over it. pif-studio does both from its Tools menu ("SD card..."), and
 * says which sectors the file came to lie on, which is what this finds.
 * The firmware looks that file up at start-up and from then on reads and writes its sectors straight through
 * pifSd. The directory entry and the FAT are never touched, so no power cut can damage the card, and the file
 * keeps its size and its place for good. What the firmware writes inside it shows up as the contents of that
 * file.
 *
 *     static uint8_t s_sector[PIF_SD_SECTOR_SIZE];
 *     PifFatFile file;
 *
 *     if (pifSd_Start(&g_sd) && pifFatLocate_File(&g_sd, s_sector, "DATA.BIN", &file)) {
 *         pifSd_Write(&g_sd, file._first_sector + n, p_block, 1);     // the nth sector of the file
 *     }
 *
 * The file has to lie in one piece, which one written in one go onto a freshly formatted card does. A file
 * the card has scattered is refused rather than written over whatever follows it, so a card that has been
 * used for other things is worth formatting again before the file is made.
 *
 * Only the root directory is looked in, and only 8.3 names are compared, which is what a long name entry
 * carries beside it anyway for a name such as DATA.BIN. FAT12, which a card of 32MB or less may carry, is
 * refused: format such a card as FAT16.
 *
 * Every call holds the CPU for as long as the card takes, as pifSd does. Call it from a task, once, at
 * start-up.
 */
#ifndef PIF_FAT_LOCATE_H
#define PIF_FAT_LOCATE_H


#include "storage/pif_sd.h"


/**
 * @class StPifFatFile
 * @brief Where a file lies on the card, as a range of sectors.
 */
typedef struct StPifFatFile
{
	// Read-only Member Variable
	uint32_t _first_sector;			///< First sector of the file, counted from the start of the card
	uint32_t _sectors;				///< Sectors it holds: its size cut down to whole sectors
	uint32_t _size;					///< Bytes the directory entry gives
	uint32_t _cluster_size;			///< Bytes of a cluster of this volume, which is what a size rounds up to
	uint8_t _fat_bits;				///< 16 or 32
} PifFatFile;


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Finds a file in the root directory and says which sectors it lies in.
 * @param p_sd Card, after pifSd_Start().
 * @param p_sector Scratch of PIF_SD_SECTOR_SIZE bytes, used while the call runs and not after it.
 * @param p_name 8.3 name, case does not matter, such as "RING.BIN".
 * @param p_file Filled in on success.
 * @return TRUE on success, otherwise FALSE with pif_error set: E_ACCESS_FAILED when the card would not be
 *         read, E_IS_NOT_FORMATED when no FAT volume was found, E_CANNOT_USE for FAT12 or a sector size
 *         other than 512, E_CANNOT_FOUND when the root directory holds no such file, and E_WRONG_DATA when
 *         it is empty, is a directory, or does not lie in one piece.
 */
BOOL pifFatLocate_File(PifSd *p_sd, uint8_t *p_sector, const char *p_name, PifFatFile *p_file);

#ifdef __cplusplus
}
#endif


#endif	// PIF_FAT_LOCATE_H
