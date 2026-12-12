// SPDX-License-Identifier: BSD-3-Clause
#include "storage/pif_fatfs.h"

#ifdef PIF_USE_FATFS

#include "diskio.h"
#include "ff.h"

// Every drive FatFs has is answered here, so a volume this does not know would reach no card at all. The
// name of the count changed with FatFs R0.13, hence both spellings.
#if defined(FF_VOLUMES) && PIF_FATFS_VOLUMES < FF_VOLUMES
#error "PIF_FATFS_VOLUMES is below FF_VOLUMES of ffconf.h: the volumes above it would reach no card"
#elif defined(_VOLUMES) && PIF_FATFS_VOLUMES < _VOLUMES
#error "PIF_FATFS_VOLUMES is below _VOLUMES of ffconf.h: the volumes above it would reach no card"
#endif


static PifSd *s_p_sd[PIF_FATFS_VOLUMES];


// The card of a drive, or NULL where there is none or it has not come up.
static PifSd *_ready(BYTE pdrv)
{
	PifSd *p_sd;

	if (pdrv >= PIF_FATFS_VOLUMES) return NULL;
	p_sd = s_p_sd[pdrv];
	return p_sd && p_sd->_type != PIF_SDT_NONE ? p_sd : NULL;
}

/**
 * @fn _sync
 * @brief Waits for the card to finish storing the sector disk_write() left with it.
 *
 * f_sync() promises that what is written has reached the media, and disk_write() no longer waits for that
 * itself. This is the one place that waiting is still done, which a client pays once per f_sync() rather
 * than on every sector. A bus module that cannot be asked has waited inside pifSd_Write() already, and says
 * so by failing the question, which ends the loop below.
 *
 * The chip select is high between two of these, so the bus is free for whatever else is wired to it while
 * the card finishes.
 */
static DRESULT _sync(PifSd *p_sd)
{
	uint32_t start = pif_cumulative_timer1ms;
	BOOL busy;

	while (pifSd_IsBusy(p_sd, &busy) && busy) {
		if (PIF_CHECK_ELAPSE_TIME_1MS(start, p_sd->write_timeout)) return RES_ERROR;
	}
	return RES_OK;
}

BOOL pifFatfs_AttachSd(uint8_t pdrv, PifSd *p_sd)
{
	if (pdrv >= PIF_FATFS_VOLUMES) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	s_p_sd[pdrv] = p_sd;
	return TRUE;
}

PifSd *pifFatfs_GetSd(uint8_t pdrv)
{
	return pdrv < PIF_FATFS_VOLUMES ? s_p_sd[pdrv] : NULL;
}


// ---- what diskio.h asks for ----

DSTATUS disk_status(BYTE pdrv)
{
	return _ready(pdrv) ? 0 : STA_NOINIT;
}

DSTATUS disk_initialize(BYTE pdrv)
{
	PifSd *p_sd;

	if (_ready(pdrv)) return 0;
	p_sd = pdrv < PIF_FATFS_VOLUMES ? s_p_sd[pdrv] : NULL;
	// pifSd_Start() wakes the card and finds what it is. It also picks a card that was put in later up.
	if (!p_sd || !pifSd_Start(p_sd)) return STA_NOINIT;
	return 0;
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, DWORD sector, UINT count)
{
	PifSd *p_sd = _ready(pdrv);

	if (pdrv >= PIF_FATFS_VOLUMES || !count) return RES_PARERR;
	if (!p_sd) return RES_NOTRDY;
	return pifSd_Read(p_sd, sector, buff, count) ? RES_OK : RES_ERROR;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, DWORD sector, UINT count)
{
	PifSd *p_sd = _ready(pdrv);

	if (pdrv >= PIF_FATFS_VOLUMES || !count) return RES_PARERR;
	if (!p_sd) return RES_NOTRDY;
	// One sector goes out and this comes back while the card is still storing it, so a task that writes a
	// sector at a time is never held for the hundred milliseconds and more a card takes now and then.
	//
	// Nothing of FatFs is left half done by it, which is what makes this safe where returning early is not:
	// the sector is in the card, this says so, and f_write() goes on exactly as it did. The waiting has only
	// moved. Every access after this one waits for the card before its command, as it always did, so what is
	// read back is what was written; pifSd_IsBusy() is how a caller finds the moment without waiting, and
	// CTRL_SYNC below is where f_sync() waits the last sector out.
	//
	// A card that is still storing one refuses the start rather than wait. FatFs cannot be sent away to come
	// back later -- the sector has to be written here -- so the wait for the card to be free is unavoidable,
	// and it is taken below with the bus let go between the questions. What is avoided is waiting a second
	// time, for the sector this call sends: the start is simply made again, and the card is left storing it
	// as it is on the path above. pifSd_Write() is for a run of sectors, for a bus module with no start of
	// its own, and for the card that refuses the start even with nothing left to store.
	if (count == 1) {
		if (pifSd_StartWrite(p_sd, sector, buff)) return RES_OK;
		if (_sync(p_sd) == RES_OK && pifSd_StartWrite(p_sd, sector, buff)) return RES_OK;
	}
	return pifSd_Write(p_sd, sector, buff, count) ? RES_OK : RES_ERROR;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
	PifSd *p_sd = _ready(pdrv);

	if (pdrv >= PIF_FATFS_VOLUMES) return RES_PARERR;
	if (!p_sd) return RES_NOTRDY;
	switch (cmd) {
	case CTRL_SYNC:			return _sync(p_sd);
	case GET_SECTOR_COUNT:	*(DWORD *)buff = p_sd->_sectors; return RES_OK;
	case GET_SECTOR_SIZE:	*(WORD *)buff = PIF_SD_SECTOR_SIZE; return RES_OK;
	case GET_BLOCK_SIZE:	*(DWORD *)buff = 1; return RES_OK;		// erase block unknown
	default:				return RES_PARERR;
	}
}

#ifndef PIF_FATFS_NO_FATTIME

/**
 * @fn get_fattime
 * @brief What FatFs stamps on a file it writes: the clock pif keeps. A board nobody has told the time reads
 *        2000-01-01 00:00, and so do its files.
 *
 * FAT holds local time in a directory entry, with no offset of its own, so the clock goes in as it is.
 * Bits: year - 1980 in 31..25, month in 24..21, day in 20..16, hour in 15..11, minute in 10..5,
 * second / 2 in 4..0 (FatFs ff.c GET_FATTIME).
 */
DWORD get_fattime(void)
{
	// pif_sigTimer1ms() keeps the clock, so it is volatile. It is copied in one go, which C++ will not do
	// from a volatile lvalue, hence the cast: a date stamp is not worth a critical section.
	PifDateTime now = *(const PifDateTime *)&pif_datetime;

	return ((DWORD)(now.year + 2000 - 1980) << 25) | ((DWORD)now.month << 21) | ((DWORD)now.day << 16) |
			((DWORD)now.hour << 11) | ((DWORD)now.minute << 5) | ((DWORD)now.second >> 1);
}

#endif	// PIF_FATFS_NO_FATTIME

#if !defined(PIF_FATFS_NO_CONVERT) && defined(_USE_LFN) && _USE_LFN != 0

/**
 * @fn ff_convert
 * @brief The code page conversion long names need. Upstream answers this from option/ccsbcs.c, which carries
 *        the table of a code page and the upper-case table of Unicode. Neither is here, and below 0x80 a code
 *        page and Unicode agree, so the ASCII range is all that is converted.
 */
WCHAR ff_convert(WCHAR chr, UINT dir)
{
	(void)dir;		// below 0x80 the conversion is the same in both directions
	return chr < 0x80 ? chr : 0;
}

WCHAR ff_wtoupper(WCHAR chr)
{
	return chr >= 'a' && chr <= 'z' ? (WCHAR)(chr - ('a' - 'A')) : chr;
}

#endif	// PIF_FATFS_NO_CONVERT

#endif	// PIF_USE_FATFS
