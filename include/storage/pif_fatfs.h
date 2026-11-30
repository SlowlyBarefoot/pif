// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_fatfs.h
 * @brief FatFs on SD cards of pif_sd.
 *
 * Answers what FatFs (http://elm-chan.org/fsw/ff/, BSD-style licence) asks of the medium it sits on with the
 * pifSd_ functions: FatFs wants sectors, pif_sd gives sectors. Nothing here knows which bus a card is on, so
 * the same file serves a card on SPI through pif_sd_spi and one on an SDIO or SDMMC peripheral through
 * pif_sd_sdio.
 *
 * FatFs is not part of pif. Add ff.c of it to the build, put ff.h, diskio.h and an ffconf.h of yours on the
 * include path and define PIF_USE_FATFS in pif_conf.h. Without PIF_USE_FATFS this compiles to nothing, so a
 * build that takes every source of pif does not need FatFs.
 *
 *     pifFatfs_AttachSd(0, &g_sd);        // drive 0 is this card
 *     f_mount(&s_fs, "", 1);              // which mounts it, through disk_initialize()
 *
 * Attaching a card does not start it: disk_initialize() calls pifSd_Start(), which is what FatFs does when
 * it mounts. So a card put in later comes up on the next mount.
 *
 * FatFs works with the CPU held, since the pifSd_ functions do: a write can keep a card busy for over 100ms
 * now and then. Call f_read() and f_write() from a task that may be held that long, and tell FatFs that one
 * task uses the card (_FS_REENTRANT 0 in ffconf.h), or give it a lock of your own.
 *
 * What this also answers for FatFs, because they are link-time functions it has no other way to reach:
 *
 * - `get_fattime()`, from the clock of pif (pif_datetime). A board nobody has told the time stamps its files
 *   2000-01-01 00:00. Define PIF_FATFS_NO_FATTIME to write your own instead.
 * - `ff_convert()` and `ff_wtoupper()`, the code page conversion long names need, for the ASCII range only,
 *   where a code page and Unicode agree. A name holding a byte above 0x7F reads back as its 8.3 alias, which
 *   only makes a listing less pretty. Define PIF_FATFS_NO_CONVERT to bring the tables of FatFs instead.
 */
#ifndef PIF_FATFS_H
#define PIF_FATFS_H


#include "core/pif.h"

#ifdef PIF_USE_FATFS

#include "storage/pif_sd.h"


/// Cards pifFatfs_AttachSd() takes, one per volume of FatFs. It has to be at least what the ffconf.h of the
/// build says, which is _VOLUMES on FatFs R0.12 and before and FF_VOLUMES after it: pif_fatfs answers for
/// every drive FatFs has, so a volume above this one would reach no card at all. pif_fatfs.c says so where
/// it can see both.
#ifndef PIF_FATFS_VOLUMES
#define PIF_FATFS_VOLUMES	1
#endif


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Gives FatFs the card a drive number means. Call it before f_mount() of that drive.
 * @param pdrv Drive number, 0 to PIF_FATFS_VOLUMES - 1.
 * @param p_sd The card, which need not have been started: FatFs starts it when it mounts. NULL takes the
 *        drive away again.
 * @return TRUE on success, otherwise FALSE with pif_error set to E_INVALID_PARAM when there is no such drive.
 */
BOOL pifFatfs_AttachSd(uint8_t pdrv, PifSd *p_sd);

/**
 * @brief The card of a drive number, or NULL when none is attached.
 * @param pdrv Drive number.
 */
PifSd *pifFatfs_GetSd(uint8_t pdrv);

#ifdef __cplusplus
}
#endif

#endif	// PIF_USE_FATFS


#endif	// PIF_FATFS_H
