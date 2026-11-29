// SPDX-License-Identifier: BSD-3-Clause
#include "storage/pif_sd_spi.h"

#include <string.h>


#define R1_IDLE				0x01
#define R1_ILLEGAL			0x04
#define R1_NONE				0xFF	///< No answer at all: no card, or nothing wired
#define R1_BUSY				0xFE	///< The card would not let go of MISO. Not an R1 either: bit 7 is set in both

#define TOKEN_START			0xFE	///< Data token of CMD17, CMD18, CMD24 and of the CSD
#define TOKEN_MULTI_WRITE	0xFC	///< Data token of each sector of CMD25
#define TOKEN_STOP			0xFD	///< Ends CMD25
#define DATA_ACCEPTED		0x05	///< Data response "stored", low 5 bits

#define ACMD(N)				(0x80 | (N))	///< Sent after CMD55


static uint8_t _xfer(PifSdSpi *p_owner, uint8_t out)
{
	uint8_t in;

	(*p_owner->__act_transfer)(p_owner, &out, &in, 1);
	return in;
}

static void _deselect(PifSdSpi *p_owner)
{
	(*p_owner->__act_select)(p_owner, FALSE);
	_xfer(p_owner, 0xFF);		// the card lets go of MISO only on a clock with the chip select high
}

/**
 * @fn _waitReady
 * @brief Waits while the card holds MISO low (busy).
 */
static BOOL _waitReady(PifSdSpi *p_owner, uint16_t timeout_ms)
{
	uint32_t start = pif_cumulative_timer1ms;

	do {
		if (_xfer(p_owner, 0xFF) == 0xFF) return TRUE;
	} while (!PIF_CHECK_ELAPSE_TIME_1MS(start, timeout_ms));
	return FALSE;
}

static BOOL _select(PifSdSpi *p_owner)
{
	(*p_owner->__act_select)(p_owner, TRUE);
	_xfer(p_owner, 0xFF);
	if (_waitReady(p_owner, p_owner->parent.write_timeout)) return TRUE;
	_deselect(p_owner);
	return FALSE;
}

/**
 * @fn _cmd
 * @brief Sends a command and returns R1. The card is left selected for what follows.
 *
 * Two failures have no R1 to give, and they call for opposite answers, so they are kept apart: R1_NONE is a
 * card that said nothing, and R1_BUSY is a card that said it was still working and never stopped. The first
 * is a card or a wire that is not there, the second is a card stuck part way through a program cycle, which
 * clocking it will not undo. Bit 7 is set in both, so neither can be mistaken for a real R1.
 */
static uint8_t _cmd(PifSdSpi *p_owner, uint8_t cmd, uint32_t arg)
{
	uint8_t frame[6], r1 = R1_NONE;
	int i;

	if (cmd & 0x80) {
		cmd &= 0x7F;
		r1 = _cmd(p_owner, 55, 0);
		if (r1 > R1_IDLE) return r1;
	}
	_deselect(p_owner);
	if (!_select(p_owner)) return R1_BUSY;

	frame[0] = 0x40 | cmd;
	frame[1] = (uint8_t)(arg >> 24);
	frame[2] = (uint8_t)(arg >> 16);
	frame[3] = (uint8_t)(arg >> 8);
	frame[4] = (uint8_t)arg;
	frame[5] = cmd == 0 ? 0x95 : cmd == 8 ? 0x87 : 0x01;		// the only CRCs SPI mode checks
	(*p_owner->__act_transfer)(p_owner, frame, NULL, sizeof(frame));
	if (cmd == 12) _xfer(p_owner, 0xFF);		// stuff byte after the stop command

	// The answer comes within 8 bytes; bit 7 is clear in it.
	for (i = 0; i < 10; i++) {
		r1 = _xfer(p_owner, 0xFF);
		if (!(r1 & 0x80)) break;
	}
	return r1;
}

static BOOL _fail(PifSdSpi *p_owner, PifSdStep step, uint8_t r1, PifError error)
{
	_deselect(p_owner);
	return pifSd_Fail(&p_owner->parent, step, r1, error);
}

/**
 * @fn _readData
 * @brief Waits for the start token and reads a data block and its CRC, which is not checked.
 */
static BOOL _readData(PifSdSpi *p_owner, uint8_t *p_data, size_t size)
{
	uint32_t start = pif_cumulative_timer1ms;
	uint8_t token;

	do {
		token = _xfer(p_owner, 0xFF);
		if (token != 0xFF) break;
	} while (!PIF_CHECK_ELAPSE_TIME_1MS(start, p_owner->parent.read_timeout));
	if (token != TOKEN_START) return FALSE;
	(*p_owner->__act_transfer)(p_owner, NULL, p_data, size);
	(*p_owner->__act_transfer)(p_owner, NULL, NULL, 2);
	return TRUE;
}

static BOOL _start(PifSd *p_sd)
{
	PifSdSpi *p_owner = (PifSdSpi *)p_sd;
	uint8_t r1 = R1_NONE, buf[16];
	uint32_t start, arg;
	int i;

	if (p_owner->__act_set_clock) (*p_owner->__act_set_clock)(p_owner, FALSE);

	// 74 clocks or more with the chip select high wake the card.
	(*p_owner->__act_select)(p_owner, FALSE);
	(*p_owner->__act_transfer)(p_owner, NULL, NULL, 10);

	// CMD0 resets it into SPI mode. A card left in the middle of a transfer may need a few.
	for (i = 0; i < 5; i++) {
		r1 = _cmd(p_owner, 0, 0);
		if (r1 == R1_IDLE) break;
	}
	if (r1 != R1_IDLE) {
		PifError error = E_ACCESS_FAILED;
		if (r1 == R1_NONE) error = E_CANNOT_FOUND;
		else if (r1 == R1_BUSY) error = E_TIMEOUT;
		return _fail(p_owner, PIF_SDS_CMD0, r1, error);
	}

	// CMD8: a version 2 card echoes the check pattern, a version 1 card calls the command illegal.
	r1 = _cmd(p_owner, 8, 0x1AA);
	if (r1 == R1_IDLE) {
		(*p_owner->__act_transfer)(p_owner, NULL, buf, 4);
		if (buf[2] != 0x01 || buf[3] != 0xAA) return _fail(p_owner, PIF_SDS_CMD8, r1, E_WRONG_DATA);
		p_sd->_type = PIF_SDT_SDSC_V2;
		arg = 1UL << 30;		// HCS: a high capacity card is welcome
	}
	else if (r1 != R1_NONE && (r1 & R1_ILLEGAL)) {
		p_sd->_type = PIF_SDT_SDSC_V1;
		arg = 0;
	}
	else return _fail(p_owner, PIF_SDS_CMD8, r1, E_ACCESS_FAILED);

	start = pif_cumulative_timer1ms;
	do {
		r1 = _cmd(p_owner, ACMD(41), arg);
		if (r1 == 0) break;
	} while (!PIF_CHECK_ELAPSE_TIME_1MS(start, p_sd->init_timeout));
	if (r1 != 0) {
		p_sd->_type = PIF_SDT_NONE;
		return _fail(p_owner, PIF_SDS_ACMD41, r1, E_TIMEOUT);
	}

	if (p_sd->_type == PIF_SDT_SDSC_V2) {
		r1 = _cmd(p_owner, 58, 0);
		if (r1 != 0) {
			p_sd->_type = PIF_SDT_NONE;
			return _fail(p_owner, PIF_SDS_CMD58, r1, E_ACCESS_FAILED);
		}
		(*p_owner->__act_transfer)(p_owner, NULL, buf, 4);
		p_sd->_ocr = ((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) | ((uint32_t)buf[2] << 8) | buf[3];
		if (p_sd->_ocr & (1UL << 30)) p_sd->_type = PIF_SDT_SDHC;		// CCS
	}
	if (p_sd->_type != PIF_SDT_SDHC) {
		r1 = _cmd(p_owner, 16, PIF_SD_SECTOR_SIZE);
		if (r1 != 0) {
			p_sd->_type = PIF_SDT_NONE;
			return _fail(p_owner, PIF_SDS_CMD16, r1, E_ACCESS_FAILED);
		}
	}

	r1 = _cmd(p_owner, 9, 0);
	if (r1 != 0 || !_readData(p_owner, buf, 16)) {
		p_sd->_type = PIF_SDT_NONE;
		return _fail(p_owner, PIF_SDS_CMD9, r1, r1 ? E_ACCESS_FAILED : E_TIMEOUT);
	}
	p_sd->_sectors = pifSd_SectorsFromCsd(buf);
	_deselect(p_owner);

	if (p_owner->__act_set_clock) (*p_owner->__act_set_clock)(p_owner, TRUE);
	return TRUE;
}

static BOOL _read(PifSd *p_sd, uint32_t sector, uint8_t *p_data, uint32_t count)
{
	PifSdSpi *p_owner = (PifSdSpi *)p_sd;
	uint8_t r1;
	uint32_t i;

	if (count == 1) {
		r1 = _cmd(p_owner, 17, pifSd_Address(p_sd, sector));
		if (r1 != 0) return _fail(p_owner, PIF_SDS_READ, r1, E_ACCESS_FAILED);
		if (!_readData(p_owner, p_data, PIF_SD_SECTOR_SIZE)) return _fail(p_owner, PIF_SDS_READ, r1, E_TIMEOUT);
		_deselect(p_owner);
		return TRUE;
	}

	r1 = _cmd(p_owner, 18, pifSd_Address(p_sd, sector));
	if (r1 != 0) return _fail(p_owner, PIF_SDS_READ, r1, E_ACCESS_FAILED);
	for (i = 0; i < count; i++) {
		if (!_readData(p_owner, p_data + i * PIF_SD_SECTOR_SIZE, PIF_SD_SECTOR_SIZE)) {
			_cmd(p_owner, 12, 0);
			return _fail(p_owner, PIF_SDS_READ, r1, E_TIMEOUT);
		}
	}
	r1 = _cmd(p_owner, 12, 0);
	if (!_waitReady(p_owner, p_sd->write_timeout)) return _fail(p_owner, PIF_SDS_READ, r1, E_TIMEOUT);
	_deselect(p_owner);
	return TRUE;
}

/**
 * @fn _sendData
 * @brief Sends one sector after its token and checks the data response, which it also hands back: that one
 *        byte is the whole of what the card says about a write it would not take, so it goes on to _fail()
 *        rather than being thrown away. Its low five bits are 0x05 when the sector is stored, 0x0B when it did
 *        not arrive whole, and 0x0D when the card refuses it, a locked card among the reasons; 0xFF or 0x00
 *        is no answer at all. The card is busy afterwards.
 */
static BOOL _sendData(PifSdSpi *p_owner, uint8_t token, const uint8_t *p_data, uint8_t *p_resp)
{
	uint8_t crc[2] = { 0xFF, 0xFF };

	_xfer(p_owner, 0xFF);
	_xfer(p_owner, token);
	(*p_owner->__act_transfer)(p_owner, p_data, NULL, PIF_SD_SECTOR_SIZE);
	(*p_owner->__act_transfer)(p_owner, crc, NULL, 2);
	*p_resp = _xfer(p_owner, 0xFF);
	return (*p_resp & 0x1F) == DATA_ACCEPTED;
}

static BOOL _write(PifSd *p_sd, uint32_t sector, const uint8_t *p_data, uint32_t count)
{
	PifSdSpi *p_owner = (PifSdSpi *)p_sd;
	uint8_t r1, resp;
	uint32_t i;

	if (count == 1) {
		r1 = _cmd(p_owner, 24, pifSd_Address(p_sd, sector));
		if (r1 != 0) return _fail(p_owner, PIF_SDS_WRITE, r1, E_ACCESS_FAILED);
		if (!_sendData(p_owner, TOKEN_START, p_data, &resp))
			return _fail(p_owner, PIF_SDS_WRITE, resp, E_WRONG_DATA);
		if (!_waitReady(p_owner, p_sd->write_timeout)) return _fail(p_owner, PIF_SDS_WRITE, r1, E_TIMEOUT);
		_deselect(p_owner);
		return TRUE;
	}

	r1 = _cmd(p_owner, 25, pifSd_Address(p_sd, sector));
	if (r1 != 0) return _fail(p_owner, PIF_SDS_WRITE, r1, E_ACCESS_FAILED);
	for (i = 0; i < count; i++) {
		if (!_sendData(p_owner, TOKEN_MULTI_WRITE, p_data + i * PIF_SD_SECTOR_SIZE, &resp) ||
				!_waitReady(p_owner, p_sd->write_timeout)) {
			_xfer(p_owner, TOKEN_STOP);
			_waitReady(p_owner, p_sd->write_timeout);
			return _fail(p_owner, PIF_SDS_WRITE, resp, E_WRONG_DATA);
		}
	}
	_xfer(p_owner, TOKEN_STOP);
	_xfer(p_owner, 0xFF);
	if (!_waitReady(p_owner, p_sd->write_timeout)) return _fail(p_owner, PIF_SDS_WRITE, r1, E_TIMEOUT);
	_deselect(p_owner);
	return TRUE;
}

static const PifSdOps c_ops = { _start, _read, _write };

BOOL pifSdSpi_Init(PifSdSpi *p_owner, PifId id, PifActSdSpiSelect act_select, PifActSdSpiTransfer act_transfer,
		PifActSdSpiSetClock act_set_clock)
{
	if (!p_owner || !act_select || !act_transfer) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifSdSpi));
	if (!pifSd_Init(&p_owner->parent, id, PIF_SDB_SPI, &c_ops)) return FALSE;
	p_owner->__act_select = act_select;
	p_owner->__act_transfer = act_transfer;
	p_owner->__act_set_clock = act_set_clock;
	return TRUE;
}
