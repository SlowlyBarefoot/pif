// SPDX-License-Identifier: BSD-3-Clause
#include "sensor/imu/pif_mpu6500_aux.h"

#include <string.h>


/**
 * @fn _transfer
 * @brief One register of the chip on the auxiliary bus, through slave 4 of the master: the address and the
 *        register go in, the master is let go, and the answer is waited for.
 * @param p_owner Pointer to the owner instance.
 * @param read TRUE to read the register, FALSE to write it.
 * @param reg Register of the chip.
 * @param p_data Byte read, or the byte to write.
 * @return TRUE on success, FALSE when a transfer failed, the chip did not answer, or the master did not
 *         finish in time.
 */
static BOOL _transfer(PifMpu6500Aux *p_owner, BOOL read, uint8_t reg, uint8_t *p_data)
{
	PifDeviceReg *p_master = p_owner->_p_master;
	uint32_t start_time;
	uint8_t status;

	// What goes out on a write is put up before the master is let go, and is ignored on a read.
	if (!read) {
		if (!pifDeviceReg_WriteRegByte(p_master, MPU6500_REG_I2C_SLV4_DO, *p_data)) return FALSE;
	}

	if (!pifDeviceReg_WriteRegByte(p_master, MPU6500_REG_I2C_SLV4_ADDR,
			(uint8_t)(MPU6500_I2C_ID_x(p_owner->_addr) | MPU6500_I2C_SLVx_RNW(read ? 1 : 0)))) return FALSE;
	if (!pifDeviceReg_WriteRegByte(p_master, MPU6500_REG_I2C_SLV4_REG, reg)) return FALSE;
	if (!pifDeviceReg_WriteRegByte(p_master, MPU6500_REG_I2C_SLV4_CTRL, MPU6500_I2C_SLV4_EN(1))) return FALSE;

	// The master clears the done bit as this register is read, so the one read that finds it set is the
	// one that also carries the result of the transaction.
	start_time = pif_cumulative_timer1ms;
	while (TRUE) {
		if (!pifDeviceReg_ReadRegByte(p_master, MPU6500_REG_I2C_MST_STATUS, &status)) return FALSE;
		if (status & MPU6500_I2C_SLV4_DONE_MASK) break;
		if (PIF_CHECK_ELAPSE_TIME_1MS(start_time, PIF_MPU6500_AUX_TIMEOUT_MS)) {
			pif_error = E_TIMEOUT;
			return FALSE;
		}
	}

	// Nothing answered at that address on the auxiliary bus.
	if (status & MPU6500_I2C_SLV4_NACK_MASK) {
		pif_error = E_RECEIVE_NACK;
		return FALSE;
	}

	if (read) return pifDeviceReg_ReadRegByte(p_master, MPU6500_REG_I2C_SLV4_DI, p_data);
	return TRUE;
}

static BOOL _read(PifDeviceReg *p_device, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
	PifMpu6500Aux *p_owner = (PifMpu6500Aux *)p_device;
	size_t i;

	// Registers of one byte are all a chip on this bus has.
	if (isize != 1) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// A run of registers is one transaction each: slave 4 carries one byte at a time.
	for (i = 0; i < size; i++) {
		if (!_transfer(p_owner, TRUE, (uint8_t)(iaddr + i), p_data + i)) return FALSE;
	}
	return TRUE;
}

static BOOL _write(PifDeviceReg *p_device, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
	PifMpu6500Aux *p_owner = (PifMpu6500Aux *)p_device;
	size_t i;

	if (isize != 1) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	for (i = 0; i < size; i++) {
		if (!_transfer(p_owner, FALSE, (uint8_t)(iaddr + i), p_data + i)) return FALSE;
	}
	return TRUE;
}

/**
 * @fn _startTransfer
 * @brief A transfer in the background, which this bus does not have: slave 4 is polled either way, and a
 *        driver that wants one reads with pifDeviceReg_Read() instead.
 */
static BOOL _startTransfer(PifDeviceReg *p_device, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
	(void)p_device;
	(void)iaddr;
	(void)isize;
	(void)p_data;
	(void)size;

	pif_error = E_CANNOT_USE;
	return FALSE;
}

static PifDeviceRegState _checkTransfer(PifDeviceReg *p_device)
{
	(void)p_device;

	return DRS_IDLE;
}

static BOOL _isBusy(PifDeviceReg *p_device)
{
	PifMpu6500Aux *p_owner = (PifMpu6500Aux *)p_device;

	// Nothing of this device holds the bus of the host, but the MPU in front of it may.
	return pifDeviceReg_IsBusy(p_owner->_p_master);
}

static const PifDeviceRegOps s_ops = {
	_read,
	_write,
	_startTransfer,
	_startTransfer,
	_checkTransfer,
	_isBusy
};


BOOL pifMpu6500Aux_Init(PifMpu6500Aux *p_owner, PifId id, PifMpu6500 *p_mpu, uint8_t addr,
		PifMpu6500I2cMstClk i2c_mst_clk)
{
	if (!p_owner || !p_mpu || !p_mpu->_p_device) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifMpu6500Aux));

	if (id == PIF_ID_AUTO) id = pif_id++;
	p_owner->_id = id;
	p_owner->_p_master = p_mpu->_p_device;
	p_owner->_addr = addr;
	pifDeviceReg_Init(&p_owner->parent, id, p_mpu->_p_device, &s_ops);

	// With the bypass on, the auxiliary bus is tied to the host bus and the master cannot drive it. It is
	// off after a reset, and it is taken away here for a host that is not on I2C at all.
	if (!pifDeviceReg_WriteRegBit8(p_owner->_p_master, MPU6500_REG_INT_PIN_CFG, MPU6500_BYPASS_EN_MASK,
			MPU6500_BYPASS_EN(0))) return FALSE;

	if (!pifDeviceReg_WriteRegBit8(p_owner->_p_master, MPU6500_REG_I2C_MST_CTRL, MPU6500_I2C_MST_CLK_MASK,
			(uint8_t)i2c_mst_clk)) return FALSE;

	// The other bits of USER_CTRL are left as they are: a host on SPI has I2C_IF_DIS among them.
	return pifDeviceReg_WriteRegBit8(p_owner->_p_master, MPU6500_REG_USER_CTRL, MPU6500_I2C_MST_EN_MASK,
			MPU6500_I2C_MST_EN(1));
}

void pifMpu6500Aux_Clear(PifMpu6500Aux *p_owner)
{
	p_owner->_p_master = NULL;
}
