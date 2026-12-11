// SPDX-License-Identifier: BSD-3-Clause
#include "storage/pif_sd_sdio.h"

#include <string.h>


/// Bits of a card status that mean the command went wrong. The rest say where the card stands.
#define STATUS_ERRORS		0xFDFFE008UL

#define OCR_POWERED_UP		0x80000000UL	///< The card has finished powering up
#define OCR_CCS				0x40000000UL	///< Card capacity status: block addressing
#define OCR_VOLTAGE			0x00FF8000UL	///< The whole 2.7V to 3.6V window, which every card takes
#define OCR_HCS				0x40000000UL	///< Host capacity support, in the argument of ACMD41

#define BUS_WIDTH_4			2				///< Argument of ACMD6 for four lines

#define STATE_POS			9				///< Where CURRENT_STATE sits in a card status
#define STATE_MASK			0x0F
#define STATE_TRAN			4				///< CURRENT_STATE of a card that is free to move data


static BOOL _cmd(PifSdSdio *p_owner, uint8_t cmd, uint32_t arg, PifSdioResp resp, uint32_t *p_resp)
{
	return (*p_owner->__act_command)(p_owner, cmd, arg, resp, p_resp);
}

/**
 * @fn _cmdR1
 * @brief Sends a command that answers with a card status and takes the error bits of that status as a failure
 *        of the command.
 */
static BOOL _cmdR1(PifSdSdio *p_owner, uint8_t cmd, uint32_t arg, PifSdioResp resp, uint32_t *p_status)
{
	*p_status = 0;
	if (!_cmd(p_owner, cmd, arg, resp, p_status)) return FALSE;
	if (*p_status & STATUS_ERRORS) {
		pif_error = E_ACCESS_FAILED;
		return FALSE;
	}
	return TRUE;
}

/**
 * @fn _acmd
 * @brief CMD55 and then an application command. CMD55 carries the address of the card, which is 0 until CMD3
 *        has given it one.
 */
static BOOL _acmd(PifSdSdio *p_owner, uint8_t cmd, uint32_t arg, PifSdioResp resp, uint32_t *p_resp)
{
	uint32_t status;

	if (!_cmdR1(p_owner, 55, (uint32_t)p_owner->parent._rca << 16, PIF_SDIO_RESP_R1, &status)) return FALSE;
	return _cmd(p_owner, cmd, arg, resp, p_resp);
}

/**
 * @fn _r2Bytes
 * @brief Lays the four words of an R2 answer out as the 16 bytes a CID or CSD register is read as, which is
 *        the same order SPI mode reads them in.
 */
static void _r2Bytes(const uint32_t *p_resp, uint8_t *p_data)
{
	int i;

	for (i = 0; i < 4; i++) {
		p_data[i * 4] = (uint8_t)(p_resp[i] >> 24);
		p_data[i * 4 + 1] = (uint8_t)(p_resp[i] >> 16);
		p_data[i * 4 + 2] = (uint8_t)(p_resp[i] >> 8);
		p_data[i * 4 + 3] = (uint8_t)p_resp[i];
	}
}

static void _setBus(PifSdSdio *p_owner, uint32_t clock_hz, uint8_t width)
{
	if (p_owner->__act_set_bus) (*p_owner->__act_set_bus)(p_owner, clock_hz, width);
}

/**
 * @fn _powerUp
 * @brief CMD8 and then ACMD41 until the card has powered up. Sets _type and _ocr.
 */
static BOOL _powerUp(PifSdSdio *p_owner)
{
	PifSd *p_sd = &p_owner->parent;
	uint32_t resp = 0, arg, start;
	BOOL answered = FALSE;

	// CMD8: a version 2 card echoes the check pattern back. A version 1 card does not answer at all, and
	// neither does a slot with no card in it, which ACMD41 below tells apart.
	if (_cmd(p_owner, 8, 0x1AA, PIF_SDIO_RESP_R7, &resp)) {
		if ((resp & 0xFFF) != 0x1AA) return pifSd_Fail(p_sd, PIF_SDS_CMD8, resp, E_WRONG_DATA);
		p_sd->_type = PIF_SDT_SDSC_V2;
		arg = OCR_HCS | OCR_VOLTAGE;
	}
	else {
		p_sd->_type = PIF_SDT_SDSC_V1;
		arg = OCR_VOLTAGE;
	}

	start = pif_cumulative_timer1ms;
	do {
		resp = 0;
		if (_acmd(p_owner, 41, arg, PIF_SDIO_RESP_R3, &resp)) {
			answered = TRUE;
			if (resp & OCR_POWERED_UP) break;
		}
	} while (!PIF_CHECK_ELAPSE_TIME_1MS(start, p_sd->init_timeout));
	if (!(resp & OCR_POWERED_UP)) {
		p_sd->_type = PIF_SDT_NONE;
		return pifSd_Fail(p_sd, PIF_SDS_ACMD41, resp, answered ? E_TIMEOUT : E_CANNOT_FOUND);
	}

	p_sd->_ocr = resp;
	if (p_sd->_type == PIF_SDT_SDSC_V2 && (resp & OCR_CCS)) p_sd->_type = PIF_SDT_SDHC;
	return TRUE;
}

/**
 * @fn _identify
 * @brief CMD2, CMD3 and CMD9: the card gets an address and gives its capacity.
 */
static BOOL _identify(PifSdSdio *p_owner)
{
	PifSd *p_sd = &p_owner->parent;
	uint32_t resp[4] = { 0, 0, 0, 0 };
	uint8_t csd[16];

	// CMD2: every card on the bus sends its CID. Nothing here needs it, but a card answers it only in the
	// state CMD3 comes after, so the step belongs in the sequence.
	if (!_cmd(p_owner, 2, 0, PIF_SDIO_RESP_R2, resp))
		return pifSd_Fail(p_sd, PIF_SDS_CMD2, 0, pif_error);

	// CMD3: the card publishes the address every later command carries.
	resp[0] = 0;
	if (!_cmd(p_owner, 3, 0, PIF_SDIO_RESP_R6, resp))
		return pifSd_Fail(p_sd, PIF_SDS_CMD3, resp[0], pif_error);
	p_sd->_rca = (uint16_t)(resp[0] >> 16);

	if (!_cmd(p_owner, 9, (uint32_t)p_sd->_rca << 16, PIF_SDIO_RESP_R2, resp))
		return pifSd_Fail(p_sd, PIF_SDS_CMD9, 0, pif_error);
	_r2Bytes(resp, csd);
	p_sd->_sectors = pifSd_SectorsFromCsd(csd);
	return TRUE;
}

static BOOL _start(PifSd *p_sd)
{
	PifSdSdio *p_owner = (PifSdSdio *)p_sd;
	uint32_t status;

	_setBus(p_owner, PIF_SD_SDIO_START_CLOCK, 1);

	// CMD0 puts whatever is in the slot into the idle state. It is answered by nothing, so it does not tell
	// an empty slot from a card.
	if (!_cmd(p_owner, 0, 0, PIF_SDIO_RESP_NONE, NULL))
		return pifSd_Fail(p_sd, PIF_SDS_CMD0, 0, E_CANNOT_FOUND);

	if (!_powerUp(p_owner)) return FALSE;
	if (!_identify(p_owner)) {
		p_sd->_type = PIF_SDT_NONE;
		return FALSE;
	}

	// CMD7: out of the stand-by state into the one data is moved in.
	if (!_cmdR1(p_owner, 7, (uint32_t)p_sd->_rca << 16, PIF_SDIO_RESP_R1B, &status)) {
		p_sd->_type = PIF_SDT_NONE;
		return pifSd_Fail(p_sd, PIF_SDS_CMD7, status, pif_error);
	}

	// A high capacity card is fixed at 512-byte blocks; a standard capacity one is told to use them.
	if (p_sd->_type != PIF_SDT_SDHC &&
			!_cmdR1(p_owner, 16, PIF_SD_SECTOR_SIZE, PIF_SDIO_RESP_R1, &status)) {
		p_sd->_type = PIF_SDT_NONE;
		return pifSd_Fail(p_sd, PIF_SDS_CMD16, status, pif_error);
	}

	// ACMD6: four data lines. A card that will not have them is left on one, which costs only speed, so this
	// is the one step whose failure does not end the start-up: _bus_width says which way it went.
	if (p_owner->use_4bit && p_owner->__act_set_bus) {
		status = 0;
		if (_acmd(p_owner, 6, BUS_WIDTH_4, PIF_SDIO_RESP_R1, &status) && !(status & STATUS_ERRORS))
			p_sd->_bus_width = 4;
	}

	_setBus(p_owner, p_owner->clock_hz, p_sd->_bus_width);
	return TRUE;
}

/**
 * @fn _status
 * @brief CMD13, for the card status after a transfer went wrong: it says what the card made of it. Whatever it
 *        answers, the failure that led here is the one reported.
 */
static uint32_t _status(PifSdSdio *p_owner)
{
	uint32_t status = 0;

	_cmd(p_owner, 13, (uint32_t)p_owner->parent._rca << 16, PIF_SDIO_RESP_R1, &status);
	return status;
}

static BOOL _read(PifSd *p_sd, uint32_t sector, uint8_t *p_data, uint32_t count)
{
	PifSdSdio *p_owner = (PifSdSdio *)p_sd;
	PifError error;
	uint32_t status;

	pif_error = E_SUCCESS;
	if ((*p_owner->__act_read)(p_owner, sector, p_data, count)) return TRUE;
	// The error of the transfer is taken first: the CMD13 below sets one of its own if it fails too.
	error = pif_error != E_SUCCESS ? pif_error : E_ACCESS_FAILED;
	status = _status(p_owner);
	return pifSd_Fail(p_sd, PIF_SDS_READ, status, error);
}

/// Hands the sectors to the port, and says what went wrong when it would not take them.
static BOOL _sendSectors(PifSd *p_sd, uint32_t sector, const uint8_t *p_data, uint32_t count)
{
	PifSdSdio *p_owner = (PifSdSdio *)p_sd;
	PifError error;
	uint32_t status;

	pif_error = E_SUCCESS;
	if ((*p_owner->__act_write)(p_owner, sector, p_data, count)) return TRUE;
	error = pif_error != E_SUCCESS ? pif_error : E_ACCESS_FAILED;
	status = _status(p_owner);
	return pifSd_Fail(p_sd, PIF_SDS_WRITE, status, error);
}

/**
 * @fn _isBusy
 * @brief CMD13, and the CURRENT_STATE of the answer it brings back.
 *
 * A card storing a sector sits in the programming state and goes back to the transfer state when it is done.
 * This is the loop the end of a write is: one turn of it, so that a caller can go away and come back rather
 * than stand here. It is one command and its 48-bit answer, a few microseconds at the full clock, and it
 * does not touch the data path.
 *
 * The error bits of a card status are taken as a failure of this call rather than passed over. They are
 * cleared by being read, so a call that let them go by would be the only place they were ever seen.
 */
static BOOL _isBusy(PifSd *p_sd, BOOL *p_busy)
{
	PifSdSdio *p_owner = (PifSdSdio *)p_sd;
	uint32_t status;

	if (!_cmdR1(p_owner, 13, (uint32_t)p_sd->_rca << 16, PIF_SDIO_RESP_R1, &status)) return FALSE;
	*p_busy = ((status >> STATE_POS) & STATE_MASK) != STATE_TRAN;
	return TRUE;
}

/**
 * @fn _write
 * @brief Writes sectors and comes back when the card has stored them.
 *
 * Where the port waits for the card itself there is nothing left to do. Where it does not -- write_no_wait --
 * the card is still storing the last sector when act_write comes back, and the wait is done here instead,
 * with CMD13. That is the one thing pifSd_Write() promises over pifSd_StartWrite().
 */
static BOOL _write(PifSd *p_sd, uint32_t sector, const uint8_t *p_data, uint32_t count)
{
	PifSdSdio *p_owner = (PifSdSdio *)p_sd;
	uint32_t start;
	BOOL busy;

	if (!_sendSectors(p_sd, sector, p_data, count)) return FALSE;
	if (!p_owner->write_no_wait) return TRUE;

	start = pif_cumulative_timer1ms;
	for (;;) {
		if (!_isBusy(p_sd, &busy)) return pifSd_Fail(p_sd, PIF_SDS_WRITE, _status(p_owner), pif_error);
		if (!busy) return TRUE;
		if (PIF_CHECK_ELAPSE_TIME_1MS(start, p_sd->write_timeout))
			return pifSd_Fail(p_sd, PIF_SDS_WRITE, 0, E_TIMEOUT);
	}
}

/**
 * @fn _startWrite
 * @brief One sector handed to the port, which leaves the card storing it.
 *
 * Only a port that says its act_write comes back early can do this: one that waits inside act_write would
 * hold the CPU for exactly what this call is there to avoid, so it answers E_CANNOT_USE rather than pretend.
 *
 * The card is asked before the sector goes out, not waited for, which is what pif_sd_spi does as well. A
 * card still storing one from before refuses the start, and the caller comes back on a later round.
 */
static BOOL _startWrite(PifSd *p_sd, uint32_t sector, const uint8_t *p_data)
{
	PifSdSdio *p_owner = (PifSdSdio *)p_sd;
	BOOL busy;

	if (!p_owner->write_no_wait) {
		pif_error = E_CANNOT_USE;
		return FALSE;
	}
	if (!_isBusy(p_sd, &busy)) return FALSE;
	if (busy) return pifSd_Fail(p_sd, PIF_SDS_WRITE, 0, E_INVALID_STATE);
	return _sendSectors(p_sd, sector, p_data, 1);
}
static const PifSdOps c_ops = { _start, _read, _write, _startWrite, _isBusy };

BOOL pifSdSdio_Init(PifSdSdio *p_owner, PifId id, PifActSdioCommand act_command, PifActSdioRead act_read,
		PifActSdioWrite act_write, PifActSdioSetBus act_set_bus)
{
	if (!p_owner || !act_command || !act_read || !act_write) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifSdSdio));
	if (!pifSd_Init(&p_owner->parent, id, PIF_SDB_SDIO, &c_ops)) return FALSE;
	p_owner->clock_hz = PIF_SD_SDIO_FULL_CLOCK;
	p_owner->use_4bit = TRUE;
	p_owner->__act_command = act_command;
	p_owner->__act_read = act_read;
	p_owner->__act_write = act_write;
	p_owner->__act_set_bus = act_set_bus;
	return TRUE;
}
