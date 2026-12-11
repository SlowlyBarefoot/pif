// SPDX-License-Identifier: BSD-3-Clause
#include "sensor/rfid/pif_rc522_spi.h"

#include <string.h>


#define RC522_SPI_HZ	10000000	///< Fastest the chip takes on SPI.

// Address byte of the chip: the register in bits 6-1, bit 0 always 0, bit 7 for a read.
#define RC522_SPI_ADDR(REG)			(uint8_t)(((REG) << 1) & 0x7E)
#define RC522_SPI_READ_ADDR(REG)	(uint8_t)(RC522_SPI_ADDR(REG) | 0x80)


/**
 * @fn _deviceRead
 * @brief Reads size bytes from one register of the chip.
 * @details A read is one frame of size + 1 bytes: the address goes out for every byte wanted, and the
 *          chip answers one byte late, so the last byte out is 0 to end the read and the first byte in
 *          is dropped.
 * @param p_device SPI device of the chip.
 * @param reg Register to read.
 * @param p_data Buffer that receives the bytes.
 * @param size Bytes to read, at most PIF_RC522_FIFO_SIZE.
 * @return TRUE on success, FALSE on failure.
 */
static BOOL _deviceRead(PifSpiDevice *p_device, uint8_t reg, uint8_t *p_data, uint8_t size)
{
	uint8_t tx[PIF_RC522_FIFO_SIZE + 1], rx[PIF_RC522_FIFO_SIZE + 1];
	uint8_t i;

	for (i = 0; i < size; i++) tx[i] = RC522_SPI_READ_ADDR(reg);
	tx[size] = 0x00;
	if (!pifSpiDevice_Transfer(p_device, tx, rx, (size_t)size + 1)) return FALSE;
	memcpy(p_data, &rx[1], size);
	return TRUE;
}

/**
 * @fn _read
 * @brief Register read of PifRc522Ops.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register to read.
 * @param p_data Buffer that receives the bytes.
 * @param size Bytes to read.
 * @return TRUE on success, FALSE on failure.
 */
static BOOL _read(PifRc522 *p_owner, uint8_t reg, uint8_t *p_data, uint8_t size)
{
	return _deviceRead((PifSpiDevice *)p_owner->_p_device->_p_context, reg, p_data, size);
}

/**
 * @fn _write
 * @brief Register write of PifRc522Ops: the address byte and then the data, in one frame.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register to write.
 * @param p_data Bytes to write.
 * @param size Bytes to write, at most PIF_RC522_FIFO_SIZE.
 * @return TRUE on success, FALSE on failure.
 */
static BOOL _write(PifRc522 *p_owner, uint8_t reg, uint8_t *p_data, uint8_t size)
{
	uint8_t tx[PIF_RC522_FIFO_SIZE + 1];

	tx[0] = RC522_SPI_ADDR(reg);
	memcpy(&tx[1], p_data, size);
	return pifSpiDevice_Transfer((PifSpiDevice *)p_owner->_p_device->_p_context, tx, NULL, (size_t)size + 1);
}

static const PifRc522Ops s_ops = { _read, _write };


BOOL pifRc522Spi_Detect(PifSpiPort *p_port, PifContext *p_context)
{
	uint8_t version;
	PifSpiRegDevice *p_reg;

	// The address byte of the chip carries the read bit itself, so iaddr_read_bit stays 0.
	p_reg = pifSpiDevice_Reg(pifSpiPort_TemporaryDevice(p_port, RC522_SPI_HZ, SDT_REG, p_context));
	if (!p_reg) return FALSE;

	if (!_deviceRead(&p_reg->parent, RC522_REG_VERSION, &version, 1)) return FALSE;
	// 0x91 and 0x92 are the NXP versions 1.0 and 2.0; the clones answer with something else again, so
	// only a bus that reads as idle is taken for no chip.
	if (version == 0x00 || version == 0xFF) {
		pif_error = E_CANNOT_FOUND;
		return FALSE;
	}
	return TRUE;
}

BOOL pifRc522Spi_Init(PifRc522 *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_context,
		const char *name)
{
	PifSpiRegDevice *p_reg;

	if (!p_owner || !p_port) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifRc522));
	// The address byte of the chip carries the read bit itself, so iaddr_read_bit stays 0.
	p_reg = pifSpiDevice_Reg(pifSpiPort_AddDevice(p_port, PIF_ID_AUTO, RC522_SPI_HZ, SDT_REG, p_context));
	if (!p_reg) return FALSE;

	p_owner->_p_device = &p_reg->reg;
	p_owner->__p_ops = &s_ops;

	if (!pifRc522_Config(p_owner, id, name)) goto fail;
	return TRUE;

fail:
	pifRc522Spi_Clear(p_owner);
	return FALSE;
}

BOOL pifRc522Spi_Clear(PifRc522 *p_owner)
{
	PifSpiDevice *p_device = p_owner->_p_device ? (PifSpiDevice *)p_owner->_p_device->_p_context : NULL;

	// The device goes first: refused, the detect task is left running rather than half torn down.
	if (p_device && !pifSpiPort_RemoveDevice(p_device->_p_port, p_device)) return FALSE;
	pifRc522_Clear(p_owner);
	p_owner->_p_device = NULL;
	return TRUE;
}