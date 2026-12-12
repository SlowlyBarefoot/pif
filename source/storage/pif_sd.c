// SPDX-License-Identifier: BSD-3-Clause
#include "storage/pif_sd.h"

#include <string.h>


static BOOL _check(PifSd *p_owner, uint32_t sector, const void *p_data, uint32_t count)
{
	if (!p_owner || !p_data || !count) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (p_owner->_type == PIF_SDT_NONE) {
		pif_error = E_INVALID_STATE;
		return FALSE;
	}
	if (sector >= p_owner->_sectors || count > p_owner->_sectors - sector) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	return TRUE;
}

BOOL pifSd_Init(PifSd *p_owner, PifId id, PifSdBus bus, const PifSdOps *p_ops)
{
	if (!p_owner || !p_ops || !p_ops->start || !p_ops->read || !p_ops->write) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	// start_write comes with is_busy: nothing else says when the card has stored the sector it was sent.
	if (p_ops->start_write && !p_ops->is_busy) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifSd));
	if (id == PIF_ID_AUTO) id = pif_id++;
	p_owner->_id = id;
	p_owner->_bus = bus;
	p_owner->_bus_width = 1;
	p_owner->init_timeout = 1000;
	p_owner->read_timeout = 200;
	p_owner->write_timeout = 500;
	p_owner->__p_ops = p_ops;
	return TRUE;
}

BOOL pifSd_Start(PifSd *p_owner)
{
	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_type = PIF_SDT_NONE;
	p_owner->_sectors = 0;
	p_owner->_ocr = 0;
	p_owner->_rca = 0;
	p_owner->_bus_width = 1;
	p_owner->_fail_step = PIF_SDS_NONE;
	p_owner->_fail_resp = 0;
	return (*p_owner->__p_ops->start)(p_owner);
}

BOOL pifSd_Read(PifSd *p_owner, uint32_t sector, uint8_t *p_data, uint32_t count)
{
	if (!_check(p_owner, sector, p_data, count)) return FALSE;
	return (*p_owner->__p_ops->read)(p_owner, sector, p_data, count);
}

BOOL pifSd_Write(PifSd *p_owner, uint32_t sector, const uint8_t *p_data, uint32_t count)
{
	if (!_check(p_owner, sector, p_data, count)) return FALSE;
	return (*p_owner->__p_ops->write)(p_owner, sector, p_data, count);
}

BOOL pifSd_IsBusy(PifSd *p_owner, BOOL *p_busy)
{
	if (!p_owner || !p_busy) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (p_owner->_type == PIF_SDT_NONE) {
		pif_error = E_INVALID_STATE;
		return FALSE;
	}
	if (!p_owner->__p_ops->is_busy) {
		pif_error = E_CANNOT_USE;
		return FALSE;
	}

	*p_busy = FALSE;
	return (*p_owner->__p_ops->is_busy)(p_owner, p_busy);
}

BOOL pifSd_StartWrite(PifSd *p_owner, uint32_t sector, const uint8_t *p_data)
{
	if (!_check(p_owner, sector, p_data, 1)) return FALSE;
	if (!p_owner->__p_ops->start_write) {
		pif_error = E_CANNOT_USE;
		return FALSE;
	}

	// This is the one call of the card that is meant to be refused now and then, and a client that is
	// refused falls back to one which waits for the card -- a wait it did not plan for, and the longest
	// thing its task does. So the refusals are counted here, where all of them pass, rather than left to
	// each client to notice. The step is cleared first so that _fail_step tells of this attempt alone:
	// PIF_SDS_NONE then means the bus module never reached the card.
	p_owner->_fail_step = PIF_SDS_NONE;
	p_owner->_fail_resp = 0;
	if ((*p_owner->__p_ops->start_write)(p_owner, sector, p_data)) return TRUE;
	p_owner->_refused++;
	return FALSE;
}

uint32_t pifSd_Address(PifSd *p_owner, uint32_t sector)
{
	return p_owner->_type == PIF_SDT_SDHC ? sector : sector * PIF_SD_SECTOR_SIZE;
}

uint32_t pifSd_SectorsFromCsd(const uint8_t *p_csd)
{
	uint32_t c_size, mult, read_bl_len;

	if ((p_csd[0] >> 6) == 1) {
		// CSD version 2: (C_SIZE + 1) x 512KB
		c_size = ((uint32_t)(p_csd[7] & 0x3F) << 16) | ((uint32_t)p_csd[8] << 8) | p_csd[9];
		return (c_size + 1) << 10;
	}
	// CSD version 1: (C_SIZE + 1) x 2^(C_SIZE_MULT + 2) x 2^READ_BL_LEN bytes
	read_bl_len = p_csd[5] & 0x0F;
	c_size = ((uint32_t)(p_csd[6] & 0x03) << 10) | ((uint32_t)p_csd[7] << 2) | (p_csd[8] >> 6);
	mult = ((p_csd[9] & 0x03) << 1) | (p_csd[10] >> 7);
	return (c_size + 1) << (mult + 2 + read_bl_len - 9);
}

BOOL pifSd_Fail(PifSd *p_owner, PifSdStep step, uint32_t resp, PifError error)
{
	p_owner->_fail_step = step;
	p_owner->_fail_resp = resp;
	pif_error = error;
	return FALSE;
}
