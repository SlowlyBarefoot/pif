// SPDX-License-Identifier: BSD-3-Clause
#include "sensor/baro/pif_bmp280_spi.h"

#include <string.h>


#define BMP280_SPI_HZ		10000000	///< Fastest the chip takes on SPI.

/// The chip tells a read from a write by bit 7 of the register address, as every MEMS sensor with a 7-bit
/// address does. It is the chip's own, so it is set here and not left to the board.
#define BMP280_READ_BIT	0x80


BOOL pifBmp280Spi_Detect(PifSpiPort *p_port, PifContext *p_context)
{
	uint8_t data;
	PifSpiRegDevice *p_reg;

	p_reg = pifSpiDevice_Reg(pifSpiPort_TemporaryDevice(p_port, BMP280_SPI_HZ, SDT_REG, p_context));
	if (!p_reg) return FALSE;
	p_reg->iaddr_read_bit = BMP280_READ_BIT;

	if (!pifDeviceReg_ReadRegByte(&p_reg->reg, BMP280_REG_ID, &data)) return FALSE;
	return data == BMP280_WHO_AM_I_CONST;
}

BOOL pifBmp280Spi_Init(PifBmp280 *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_context)
{
	PifSpiRegDevice *p_reg;

	if (!p_owner || !p_port) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifBmp280));
	p_reg = pifSpiDevice_Reg(pifSpiPort_AddDevice(p_port, PIF_ID_AUTO, BMP280_SPI_HZ, SDT_REG, p_context));
	if (!p_reg) return FALSE;
	p_reg->iaddr_read_bit = BMP280_READ_BIT;

	p_owner->_p_device = &p_reg->reg;
	if (!pifBmp280_Config(p_owner, id)) goto fail;
	return TRUE;

fail:
	pifBmp280Spi_Clear(p_owner);
	return FALSE;
}

BOOL pifBmp280Spi_Clear(PifBmp280 *p_owner)
{
	PifSpiDevice *p_device = p_owner->_p_device ? (PifSpiDevice *)p_owner->_p_device->_p_context : NULL;

	// The device goes first: refused, the measurement task is left running rather than half torn down.
	if (p_device && !pifSpiPort_RemoveDevice(p_device->_p_port, p_device)) return FALSE;
	if (p_owner->_p_task) {
		pifTaskManager_Remove(p_owner->_p_task);
		p_owner->_p_task = NULL;
	}
	p_owner->_p_device = NULL;
	return TRUE;
}
