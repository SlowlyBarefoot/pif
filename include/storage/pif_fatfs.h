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
// ---- a write is finished early, never left half done ----
//
// disk_write() of a single sector comes back while the card is still storing it, so a task that writes one
// sector at a time is never held through the hundred milliseconds and more a card takes now and then. What
// makes that safe is that FatFs is told the write succeeded, and it did: the sector is in the card. f_write()
// goes on exactly as it always has, and all that is left over is the card's own storing, which the next
// command on the bus waits out by itself.
//
// Coming back with the write half done is the other thing, and that does not work. It is tempting -- f_write()
// leaves what it did write in *bw, which looks like the makings of it -- but at a cluster boundary f_write()
// moves FIL.clust on to the next cluster before it calls disk_write(), so a call that ends there leaves the
// file pointing at a cluster the file pointer has not reached. The next call sees the file pointer still on
// the boundary and follows the chain again, and the write lands a cluster further on every time, with what
// was skipped left as it was. Nothing reports it: the file keeps the right size and reads back as holes.
//
// So, the two sides of it. A caller that must not be held asks the card with pifSd_IsBusy() before it starts
// and gives the round up while the answer is TRUE, and what it writes then has to be one sector: a run of
// them is handed to the card whole and waited out, as it was. f_sync() is where the last sector is waited
// for, in CTRL_SYNC.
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
