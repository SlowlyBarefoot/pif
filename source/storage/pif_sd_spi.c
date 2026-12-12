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


/// Moves bytes on the bus the card is on. The port is held by then, so this cannot be refused.
static void _bytes(PifSdSpi *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
	pifSpiDevice_Transfer(p_owner->__p_device, p_write, p_read, size);
}

static uint8_t _xfer(PifSdSpi *p_owner, uint8_t out)
{
	uint8_t in;

	_bytes(p_owner, &out, &in, 1);
	return in;
}

/// Lets the chip select go high and gives the card one more clock on it, which is the only thing that
/// makes it let go of MISO. The port stays held: this ends a conversation, not the operation.
static void _deselect(PifSdSpi *p_owner)
{
	pifSpiDevice_Select(p_owner->__p_device, FALSE);
	_xfer(p_owner, 0xFF);
}

/**
 * @fn _begin
 * @brief Takes the bus for the card, with the chip select high.
 *
 * Every operation of the card starts here and ends at _end() or _fail(), so the chip select of the card
 * never goes low while something else on the same bus is mid-conversation, and nothing else cuts into the
 * card. A bus held by another device comes back as E_INVALID_STATE, which is also what a caller gets.
 */
static BOOL _begin(PifSdSpi *p_owner)
{
	return pifSpiDevice_Take(p_owner->__p_device);
}

/// Ends an operation that worked: chip select high, one last clock, and the bus back.
static void _end(PifSdSpi *p_owner)
{
	_deselect(p_owner);
	pifSpiDevice_Give(p_owner->__p_device);
}

/// Sets the clock the bus is to drive the card at. Both calls of it are made with the chip select high, so
/// the new clock is on the wire by the time the card is next selected.
static void _clock(PifSdSpi *p_owner, uint32_t hz)
{
	pifSpiDevice_SetClock(p_owner->__p_device, hz);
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

/**
 * @fn _select
 * @brief Pulls the chip select low and waits timeout_ms for the card to let go of MISO.
 *
 * A timeout_ms of 0 asks once and gives up. That is what pifSd_StartWrite() passes: it would rather come
 * straight back and leave its caller free than stand here while the card stores a sector from before.
 */
static BOOL _select(PifSdSpi *p_owner, uint16_t timeout_ms)
{
	pifSpiDevice_Select(p_owner->__p_device, TRUE);
	_xfer(p_owner, 0xFF);
	if (_waitReady(p_owner, timeout_ms)) return TRUE;
	_deselect(p_owner);
	return FALSE;
}

/**
 * @fn _cmdTimeout
 * @brief Sends a command and returns R1, waiting timeout_ms for the card first. It is left selected for what
 *        follows.
 *
 * Two failures have no R1 to give, and they call for opposite answers, so they are kept apart: R1_NONE is a
 * card that said nothing, and R1_BUSY is a card that said it was still working and never stopped. The first
 * is a card or a wire that is not there, the second is a card stuck part way through a program cycle, which
 * clocking it will not undo. Bit 7 is set in both, so neither can be mistaken for a real R1. A timeout_ms of
 * 0 asks once, so R1_BUSY then means no more than "not this moment", which is how _startWrite() reads it.
 */
static uint8_t _cmdTimeout(PifSdSpi *p_owner, uint8_t cmd, uint32_t arg, uint16_t timeout_ms)
{
	uint8_t frame[6], r1 = R1_NONE;
	int i;

	if (cmd & 0x80) {
		cmd &= 0x7F;
		r1 = _cmdTimeout(p_owner, 55, 0, timeout_ms);
		if (r1 > R1_IDLE) return r1;
	}
	_deselect(p_owner);
	if (!_select(p_owner, timeout_ms)) return R1_BUSY;

	frame[0] = 0x40 | cmd;
	frame[1] = (uint8_t)(arg >> 24);
	frame[2] = (uint8_t)(arg >> 16);
	frame[3] = (uint8_t)(arg >> 8);
	frame[4] = (uint8_t)arg;
	frame[5] = cmd == 0 ? 0x95 : cmd == 8 ? 0x87 : 0x01;		// the only CRCs SPI mode checks
	_bytes(p_owner, frame, NULL, sizeof(frame));
	if (cmd == 12) _xfer(p_owner, 0xFF);		// stuff byte after the stop command

	// The answer comes within 8 bytes; bit 7 is clear in it.
	for (i = 0; i < 10; i++) {
		r1 = _xfer(p_owner, 0xFF);
		if (!(r1 & 0x80)) break;
	}
	return r1;
}

/// Sends a command, waiting for the card as long as a write may keep it busy. Every call that holds the CPU
/// until the card is done uses this.
static uint8_t _cmd(PifSdSpi *p_owner, uint8_t cmd, uint32_t arg)
{
	return _cmdTimeout(p_owner, cmd, arg, p_owner->parent.write_timeout);
}

static BOOL _fail(PifSdSpi *p_owner, PifSdStep step, uint8_t r1, PifError error)
{
	_end(p_owner);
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
	_bytes(p_owner, NULL, p_data, size);
	_bytes(p_owner, NULL, NULL, 2);
	return TRUE;
}

static BOOL _start(PifSd *p_sd)
{
	PifSdSpi *p_owner = (PifSdSpi *)p_sd;
	uint8_t r1 = R1_NONE, buf[16];
	uint32_t start, arg;
	int i;

	if (!_begin(p_owner)) return FALSE;
	_clock(p_owner, p_owner->start_hz);

	// 74 clocks or more with the chip select high wake the card. _begin() has left it high, and the slow
	// clock reaches the bus at the first chip select after this.
	_bytes(p_owner, NULL, NULL, 10);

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
		_bytes(p_owner, NULL, buf, 4);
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
		_bytes(p_owner, NULL, buf, 4);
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

	_deselect(p_owner);				// the last conversation of the start-up is over
	_clock(p_owner, p_owner->hz);	// and the full clock goes on the bus here, before anything is selected
	pifSpiDevice_Give(p_owner->__p_device);
	return TRUE;
}

static BOOL _read(PifSd *p_sd, uint32_t sector, uint8_t *p_data, uint32_t count)
{
	PifSdSpi *p_owner = (PifSdSpi *)p_sd;
	uint8_t r1;
	uint32_t i;

	if (!_begin(p_owner)) return FALSE;

	if (count == 1) {
		r1 = _cmd(p_owner, 17, pifSd_Address(p_sd, sector));
		if (r1 != 0) return _fail(p_owner, PIF_SDS_READ, r1, E_ACCESS_FAILED);
		if (!_readData(p_owner, p_data, PIF_SD_SECTOR_SIZE)) return _fail(p_owner, PIF_SDS_READ, r1, E_TIMEOUT);
		_end(p_owner);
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
	_end(p_owner);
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
	_bytes(p_owner, p_data, NULL, PIF_SD_SECTOR_SIZE);
	_bytes(p_owner, crc, NULL, 2);
	*p_resp = _xfer(p_owner, 0xFF);
	return (*p_resp & 0x1F) == DATA_ACCEPTED;
}

static BOOL _write(PifSd *p_sd, uint32_t sector, const uint8_t *p_data, uint32_t count)
{
	PifSdSpi *p_owner = (PifSdSpi *)p_sd;
	uint8_t r1, resp;
	uint32_t i;

	if (!_begin(p_owner)) return FALSE;

	if (count == 1) {
		r1 = _cmd(p_owner, 24, pifSd_Address(p_sd, sector));
		if (r1 != 0) return _fail(p_owner, PIF_SDS_WRITE, r1, E_ACCESS_FAILED);
		if (!_sendData(p_owner, TOKEN_START, p_data, &resp))
			return _fail(p_owner, PIF_SDS_WRITE, resp, E_WRONG_DATA);
		if (!_waitReady(p_owner, p_sd->write_timeout)) return _fail(p_owner, PIF_SDS_WRITE, r1, E_TIMEOUT);
		_end(p_owner);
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
	_end(p_owner);
	return TRUE;
}

/**
 * @fn _pollReady
 * @brief Asks once whether the card has let go of MISO, with the chip select low for that one byte only.
 *
 * This is what _waitReady() does in a loop, taken apart so that a task can come back to it. Between two of
 * these the chip select is high, which is what leaves the bus to whatever else is wired to it while the card
 * stores a sector.
 *
 * The byte thrown away first is what _select() sends for the same reason: a card drives MISO only once it
 * has been clocked with the chip select low, so the first byte after it falls is the idle line and reads as
 * 0xFF whatever the card is doing. Reading that one as the answer tells a caller a busy card is free, and
 * the caller then pays for it in the command that follows, which does send the byte and is refused.
 */
static BOOL _pollReady(PifSdSpi *p_owner)
{
	uint8_t resp;

	pifSpiDevice_Select(p_owner->__p_device, TRUE);
	_xfer(p_owner, 0xFF);			// force DO enabled: the answer is the byte after this one
	resp = _xfer(p_owner, 0xFF);
	_deselect(p_owner);
	return resp == 0xFF;
}

static BOOL _isBusy(PifSd *p_sd, BOOL *p_busy)
{
	PifSdSpi *p_owner = (PifSdSpi *)p_sd;

	if (!_begin(p_owner)) return FALSE;
	*p_busy = !_pollReady(p_owner);
	pifSpiDevice_Give(p_owner->__p_device);
	return TRUE;
}

/**
 * @fn _startWrite
 * @brief One CMD24 and its sector, and then the chip select goes high without waiting for the card.
 *
 * This is _write() of a single sector with the _waitReady() at the end left out: the card goes on storing
 * the sector with the bus free for whatever else is wired to it, and pifSd_IsBusy() is what says when it is
 * done. The card is not stood over at the start either. The command goes out with no wait at all, so a card
 * still storing a sector from before answers R1_BUSY, and that comes back as E_INVALID_STATE rather than
 * being waited out; a caller asks pifSd_IsBusy() first and tries again later.
 */
static BOOL _startWrite(PifSd *p_sd, uint32_t sector, const uint8_t *p_data)
{
	PifSdSpi *p_owner = (PifSdSpi *)p_sd;
	uint8_t r1, resp;

	if (!_begin(p_owner)) return FALSE;

	r1 = _cmdTimeout(p_owner, 24, pifSd_Address(p_sd, sector), 0);
	if (r1 == R1_BUSY) return _fail(p_owner, PIF_SDS_WRITE, r1, E_INVALID_STATE);
	if (r1 != 0) return _fail(p_owner, PIF_SDS_WRITE, r1, E_ACCESS_FAILED);
	if (!_sendData(p_owner, TOKEN_START, p_data, &resp))
		return _fail(p_owner, PIF_SDS_WRITE, resp, E_WRONG_DATA);
	_end(p_owner);			// no _waitReady(): the card stores it with the bus free
	return TRUE;
}

static const PifSdOps c_ops = { _start, _read, _write, _startWrite, _isBusy };

BOOL pifSdSpi_Init(PifSdSpi *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_context)
{
	PifSpiDevice *p_device;

	if (!p_owner || !p_port) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifSdSpi));
	if (!pifSd_Init(&p_owner->parent, id, PIF_SDB_SPI, &c_ops)) return FALSE;

	// The card comes up at the slow clock the specification asks for, and pifSd_Start() raises it to hz.
	p_device = pifSpiPort_AddDevice(p_port, PIF_ID_AUTO, PIF_SD_SPI_START_HZ, SDT_BUS, p_context);
	if (!p_device) return FALSE;

	p_owner->__p_device = p_device;
	p_owner->start_hz = PIF_SD_SPI_START_HZ;
	p_owner->hz = PIF_SD_SPI_HZ;
	return TRUE;
}

BOOL pifSdSpi_Clear(PifSdSpi *p_owner)
{
	if (!p_owner || !p_owner->__p_device) return TRUE;

	if (!pifSpiPort_RemoveDevice(p_owner->__p_device->_p_port, p_owner->__p_device)) return FALSE;
	p_owner->__p_device = NULL;
	return TRUE;
}
