// SPDX-License-Identifier: BSD-3-Clause
// An SD card in SD mode, in memory, at the level the bus works at: one command in, its answer out. It keeps the
// card states the specification asks for, so a command sent out of turn is refused the way a card refuses it,
// and the data path is a plain copy, as a peripheral with its own DMA and CRC makes it. Every command advances
// pif's millisecond clock, so the timeouts of pif_sd_sdio run out in a test.
#ifndef SDIO_EMU_H
#define SDIO_EMU_H

#include "storage/pif_sd_sdio.h"

#include <stdio.h>
#include <string.h>


#define EMU_SECTORS			2048		// 1MB: the smallest a CSD version 2 can give is 1024 sectors
#define EMU_RCA				0x4567		// what CMD3 publishes

#define EMU_STATUS_READY	0x00000100UL	///< READY_FOR_DATA
#define EMU_STATUS_ILLEGAL	0x00400000UL	///< ILLEGAL_COMMAND, one of the bits pif_sd_sdio takes as a failure
#define EMU_STATUS_PARAM	0x40000000UL	///< OUT_OF_RANGE

typedef enum
{
	EMU_NO_CARD,
	EMU_SDSC_V1,
	EMU_SDSC_V2,
	EMU_SDHC
} EmuCardKind;

// The card states a start-up walks through.
typedef enum
{
	EMU_ST_IDLE,			// after CMD0, before the card has powered up
	EMU_ST_READY,			// ACMD41 says it is powered up
	EMU_ST_IDENT,			// CMD2 answered, waiting for CMD3
	EMU_ST_STBY,			// it has an address
	EMU_ST_TRAN				= 4,	// CMD7 selected it: data may move
	EMU_ST_PRG				= 7	// storing a sector. s_emu_busy puts the card here, CMD13 alone sees it
} EmuCardState;

static EmuCardKind s_emu_kind = EMU_SDHC;
static uint8_t s_emu_media[EMU_SECTORS][PIF_SD_SECTOR_SIZE];
static EmuCardState s_emu_state;
static BOOL s_emu_app;					// CMD55 came just before
static int s_emu_acmd41;				// ACMD41 so far
static int s_emu_acmd41_needed = 3;		// how many it takes to power up; -1 for never
static BOOL s_emu_refuse_4bit;			// the card will not take ACMD6
static BOOL s_emu_fail_read;
static BOOL s_emu_fail_write;
static BOOL s_emu_fail_status;			// CMD13 goes unanswered too
static int s_emu_busy;					// CMD13 answers "programming" this many more times
static int s_emu_busy_after;			// how long a write leaves the card storing, 0 for a port that waited itself
static uint16_t s_emu_rca;
static uint32_t s_emu_clock_hz;			// what act_set_bus was told last
static uint8_t s_emu_width;
static int s_emu_cmd_count[64];
static int s_emu_acmd_count[64];


static void _emuReset(EmuCardKind kind)
{
	s_emu_kind = kind;
	s_emu_state = EMU_ST_IDLE;
	s_emu_app = FALSE;
	s_emu_acmd41 = 0;
	s_emu_acmd41_needed = 3;
	s_emu_refuse_4bit = FALSE;
	s_emu_fail_read = FALSE;
	s_emu_fail_write = FALSE;
	s_emu_fail_status = FALSE;
	s_emu_busy = 0;
	s_emu_busy_after = 0;
	s_emu_rca = 0;
	s_emu_clock_hz = 0;
	s_emu_width = 0;
	memset(s_emu_cmd_count, 0, sizeof(s_emu_cmd_count));
	memset(s_emu_acmd_count, 0, sizeof(s_emu_acmd_count));
}

static void _emuCsd(uint8_t *p)
{
	memset(p, 0, 16);
	if (s_emu_kind == EMU_SDHC) {
		uint32_t c_size = EMU_SECTORS / 1024 - 1;
		p[0] = 0x40;		// CSD version 2
		p[7] = (uint8_t)((c_size >> 16) & 0x3F);
		p[8] = (uint8_t)(c_size >> 8);
		p[9] = (uint8_t)c_size;
	}
	else {
		// READ_BL_LEN 9, C_SIZE_MULT 7: (C_SIZE + 1) x 512 sectors
		uint32_t c_size = EMU_SECTORS / 512 - 1;
		p[5] = 9;
		p[6] = (uint8_t)((c_size >> 10) & 0x03);
		p[7] = (uint8_t)(c_size >> 2);
		p[8] = (uint8_t)((c_size & 0x03) << 6);
		p[9] = 0x03;		// C_SIZE_MULT high bits
		p[10] = 0x80;		// C_SIZE_MULT low bit
	}
}

static void _emuBytesToR2(const uint8_t *p_data, uint32_t *p_resp)
{
	int i;

	for (i = 0; i < 4; i++)
		p_resp[i] = ((uint32_t)p_data[i * 4] << 24) | ((uint32_t)p_data[i * 4 + 1] << 16) |
				((uint32_t)p_data[i * 4 + 2] << 8) | p_data[i * 4 + 3];
}

static uint32_t _emuStatus(void)
{
	return EMU_STATUS_READY | ((uint32_t)s_emu_state << 9);
}

/**
 * @fn _emuNoAnswer
 * @brief What a card that says nothing looks like to the port: the command times out.
 */
static BOOL _emuNoAnswer(void)
{
	pif_error = E_TIMEOUT;
	return FALSE;
}

static BOOL _emuCommand(PifSdSdio *p_owner, uint8_t cmd, uint32_t arg, PifSdioResp resp, uint32_t *p_resp)
{
	BOOL app = s_emu_app;
	uint8_t reg[16];

	(void)p_owner;
	pif_sigTimer1ms();
	s_emu_app = FALSE;
	if (app) s_emu_acmd_count[cmd & 0x3F]++;
	else s_emu_cmd_count[cmd & 0x3F]++;

	// CMD0 is answered by nothing at all, so even an empty slot takes it.
	if (cmd == 0) {
		if (resp != PIF_SDIO_RESP_NONE) return _emuNoAnswer();
		s_emu_state = EMU_ST_IDLE;
		s_emu_acmd41 = 0;
		s_emu_rca = 0;
		return TRUE;
	}
	if (s_emu_kind == EMU_NO_CARD) return _emuNoAnswer();

	switch (app ? 0x80 | cmd : cmd) {
	case 8:
		// A version 1 card does not know the command and leaves the host waiting.
		if (s_emu_kind == EMU_SDSC_V1) return _emuNoAnswer();
		p_resp[0] = arg & 0xFFF;			// the voltage and the check pattern, echoed
		return TRUE;

	case 55:
		s_emu_app = TRUE;
		p_resp[0] = _emuStatus();
		return TRUE;

	case 0x80 | 41:
		// A high capacity card stays unpowered unless the host says it takes high capacity.
		if (s_emu_kind == EMU_SDHC && !(arg & (1UL << 30))) {
			p_resp[0] = 0;
			return TRUE;
		}
		s_emu_acmd41++;
		if (s_emu_acmd41_needed >= 0 && s_emu_acmd41 >= s_emu_acmd41_needed && s_emu_state == EMU_ST_IDLE)
			s_emu_state = EMU_ST_READY;
		p_resp[0] = (s_emu_state == EMU_ST_IDLE ? 0 : 0x80000000UL) |
				(s_emu_kind == EMU_SDHC ? 0x40000000UL : 0) | 0x00FF8000UL;
		return TRUE;

	case 2:
		if (s_emu_state != EMU_ST_READY) return _emuNoAnswer();
		memset(reg, 0x5A, sizeof(reg));		// a CID nothing reads
		_emuBytesToR2(reg, p_resp);
		s_emu_state = EMU_ST_IDENT;
		return TRUE;

	case 3:
		if (s_emu_state != EMU_ST_IDENT) return _emuNoAnswer();
		s_emu_rca = EMU_RCA;
		s_emu_state = EMU_ST_STBY;
		p_resp[0] = ((uint32_t)s_emu_rca << 16) | (_emuStatus() & 0xFFFF);
		return TRUE;

	case 9:
		if (s_emu_state != EMU_ST_STBY || (arg >> 16) != s_emu_rca) return _emuNoAnswer();
		_emuCsd(reg);
		_emuBytesToR2(reg, p_resp);
		return TRUE;

	case 7:
		if ((arg >> 16) != s_emu_rca) return _emuNoAnswer();
		s_emu_state = EMU_ST_TRAN;
		p_resp[0] = _emuStatus();
		return TRUE;

	case 16:
		if (s_emu_state != EMU_ST_TRAN) return _emuNoAnswer();
		p_resp[0] = _emuStatus() | (arg == PIF_SD_SECTOR_SIZE ? 0 : EMU_STATUS_PARAM);
		return TRUE;

	case 0x80 | 6:
		if (s_emu_state != EMU_ST_TRAN) return _emuNoAnswer();
		p_resp[0] = _emuStatus() | (s_emu_refuse_4bit ? EMU_STATUS_ILLEGAL : 0);
		return TRUE;

	case 13:
		if (s_emu_fail_status) return _emuNoAnswer();
		if (s_emu_busy > 0) {		// still storing what it was given last
			s_emu_busy--;
			p_resp[0] = EMU_STATUS_READY | ((uint32_t)EMU_ST_PRG << 9);
			return TRUE;
		}
		p_resp[0] = _emuStatus();
		return TRUE;

	default:
		p_resp[0] = _emuStatus() | EMU_STATUS_ILLEGAL;
		return TRUE;
	}
}

static BOOL _emuRead(PifSdSdio *p_owner, uint32_t sector, uint8_t *p_data, uint32_t count)
{
	(void)p_owner;
	s_emu_busy = 0;		// a port waits for the card before the transfer, which is where that wait belongs
	if (s_emu_fail_read) {
		pif_error = E_TIMEOUT;
		return FALSE;
	}
	if (s_emu_state != EMU_ST_TRAN || sector + count > EMU_SECTORS) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	memcpy(p_data, s_emu_media[sector], count * PIF_SD_SECTOR_SIZE);
	return TRUE;
}

static BOOL _emuWrite(PifSdSdio *p_owner, uint32_t sector, const uint8_t *p_data, uint32_t count)
{
	(void)p_owner;
	s_emu_busy = 0;		// a port waits for the card before the transfer, which is where that wait belongs
	if (s_emu_fail_write) {
		pif_error = E_WRONG_DATA;
		return FALSE;
	}
	if (s_emu_state != EMU_ST_TRAN || sector + count > EMU_SECTORS) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	memcpy(s_emu_media[sector], p_data, count * PIF_SD_SECTOR_SIZE);
	s_emu_busy = s_emu_busy_after;		// a port with write_no_wait leaves the card storing the last sector
	return TRUE;
}

static void _emuSetBus(PifSdSdio *p_owner, uint32_t clock_hz, uint8_t width)
{
	(void)p_owner;
	s_emu_clock_hz = clock_hz;
	s_emu_width = width;
}

#endif	// SDIO_EMU_H
