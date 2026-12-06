// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_rc522_i2c.h
 * @brief Attaches an MFRC522 on I2C: detection and initialization of a PifRc522.
 *
 * The chip is on I2C when its EA pin is high, which the usual RC522 board does not do: there EA is
 * tied low and pif_rc522_spi is the one to use. On I2C the registers are addressed plainly, and the
 * chip does not step the address on by itself, so reading several bytes from RC522_REG_FIFO_DATA
 * empties the FIFO as it should. Leave max_transfer_size of the device at 0 for that: a port that
 * splits a read would move the address on between the pieces and the FIFO data would come back wrong.
 */
#ifndef PIF_RC522_I2C_H
#define PIF_RC522_I2C_H


#include "communication/pif_i2c.h"
#include "sensor/rfid/pif_rc522.h"


/// 7 bit address of the chip, with N the value of its ADR_2 to ADR_0 pins (0 to 7).
#define PIF_RC522_I2C_ADDR(N)		(uint8_t)(0x28 + ((N) & 0x07))


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tells whether an MFRC522 answers at an address on the port, by reading its version register
 *        through a temporary device.
 * @param p_i2c I2C port the device is on.
 * @param addr 7 bit address, from PIF_RC522_I2C_ADDR().
 * @param p_context Context handed to the port functions of the device.
 * @return TRUE when one answered, FALSE otherwise.
 */
BOOL pifRc522I2c_Detect(PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context);

/**
 * @brief Adds the MFRC522 to the I2C port and sets it up with pifRc522_Config().
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_i2c I2C port the device is on.
 * @param addr 7 bit address, from PIF_RC522_I2C_ADDR().
 * @param p_context Context handed to the port functions of the device.
 * @param name Name of the detect task. If NULL, "RC522" is used.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522I2c_Init(PifRc522 *p_owner, PifId id, PifI2cPort *p_i2c, uint8_t addr, PifContext *p_context,
		const char *name);

/**
 * @brief Removes the detect task and the device of the reader from the port.
 * @param p_owner Pointer to the owner instance.
 */
void pifRc522I2c_Clear(PifRc522 *p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_RC522_I2C_H
