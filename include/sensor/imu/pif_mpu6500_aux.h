// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_mpu6500_aux.h
 * @brief A device on the auxiliary I2C bus of an MPU-6500 family chip, as a PifDeviceReg of its own.
 *
 * The MPU-6500, MPU-9250 and MPU-9255 carry an I2C master beside the host interface, and a chip on that bus
 * -- the AK8963 inside an MPU-9250 above all -- is reached only through it. Slave 4 of that master does one
 * register at a time and waits, which is exactly a register access, so this module hands the driver of such a
 * chip a PifDeviceReg that speaks through it. The driver then works unchanged, and it no longer matters
 * whether the host talks to the MPU over I2C or over SPI: the bypass, which only I2C can use, is not needed.
 *
 * What it does not do is read a chip over and over: every access costs four or five register accesses of the
 * MPU, which is right for a setup and wrong for a sample. For that the master has slaves 0 to 3, which read
 * a run of registers once per sample into the external sensor registers of the MPU, and the driver of the
 * board -- pif_gy91, say -- reads the sample from there.
 */
#ifndef PIF_MPU6500_AUX_H
#define PIF_MPU6500_AUX_H


#include "sensor/imu/pif_mpu6500.h"


#ifndef PIF_MPU6500_AUX_TIMEOUT_MS
/// How long one access of slave 4 is given to report itself done. A transaction of one byte at the slowest
/// clock of the master takes well under a millisecond.
#define PIF_MPU6500_AUX_TIMEOUT_MS	10
#endif


/**
 * @class StPifMpu6500Aux
 * @brief One chip on the auxiliary I2C bus of an MPU-6500 family chip.
 */
typedef struct StPifMpu6500Aux
{
	// Read-only Member Variable
	/// What the driver of the chip on the auxiliary bus is given. First in the structure, as every device of
	/// a bus has it.
	PifDeviceReg parent;
	PifId _id;					///< Instance ID
	PifDeviceReg *_p_master;	///< The MPU the auxiliary bus belongs to
	uint8_t _addr;				///< Address of the chip on the auxiliary bus
} PifMpu6500Aux;


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Turns the auxiliary I2C master of the MPU on, takes the bypass away and makes the chip at addr on
 *        that bus a device of its own. &p_owner->parent is what its driver is given.
 *        Blocking reads and writes of one register at a time are all the device does: a transfer started in
 *        the background is refused with E_CANNOT_USE, since slave 4 would have to be polled for it anyway.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_mpu MPU whose auxiliary bus the chip is on, already set up.
 * @param addr Address of the chip on the auxiliary bus.
 * @param i2c_mst_clk Clock of the auxiliary I2C master.
 * @return TRUE on success, FALSE when a parameter is wrong or a transfer failed.
 */
BOOL pifMpu6500Aux_Init(PifMpu6500Aux *p_owner, PifId id, PifMpu6500 *p_mpu, uint8_t addr,
		PifMpu6500I2cMstClk i2c_mst_clk);

/**
 * @brief Forgets the chip. The auxiliary master of the MPU is left as it is, since other chips may still be
 *        on it.
 * @param p_owner Pointer to the owner instance.
 */
void pifMpu6500Aux_Clear(PifMpu6500Aux *p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_MPU6500_AUX_H
