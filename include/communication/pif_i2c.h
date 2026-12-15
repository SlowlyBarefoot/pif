// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_i2c.h
 * @brief I2C port with the devices on it, as PifDeviceReg devices.
 *
 * The platform gives a PifI2cPort the functions that move bytes on its bus. Each slave on the bus is a
 * PifI2cDevice, and the drivers of the slaves use it through &device->parent with the pifDeviceReg_ functions. A
 * transfer can run in the background and end with pifI2cPort_sigEndTransfer() or act_check. A read or a write
 * started with pifDeviceReg_StartRead() or pifDeviceReg_StartWrite() then returns at once, and the port is held
 * until that transfer ends.
 *
 * ---- waiting and not waiting are two ways of moving the same bytes ----
 *
 * act_read and act_write are what the port must have, and they are the way that waits: a blocking transfer
 * goes out through them and is over when they say it is. act_start_read and act_start_write are optional,
 * and they are the way that does not: a transfer from pifDeviceReg_StartRead() or pifDeviceReg_StartWrite()
 * goes out through them and is reported over later, by pifI2cPort_sigEndTransfer() or act_check.
 *
 * They are two actions and not one because a peripheral usually offers both and they are not the same code.
 * A board with a blocking call and a DMA (HAL_I2C_Mem_Read and HAL_I2C_Mem_Read_DMA, say) gives the first as
 * act_read and the second as act_start_read, and then a driver that waits waits in the peripheral instead of
 * spinning on a flag, while a driver that cannot be held gets the DMA. A board that gave only one of them
 * had to make every caller live with that choice.
 *
 * A port that has no background transfer leaves act_start_read and act_start_write NULL, and a started
 * transfer falls back to act_read or act_write: it is already over when the start returns, and
 * pifDeviceReg_CheckTransfer() still reports it once. That is what every port in the tree did before these
 * two existed, so nothing has to be written again to go on working.
 *
 * Either way act_check and act_recover and pifI2cPort_sigEndTransfer() are about the started transfer
 * whichever action carried it out.
 *
 * ---- a transfer holds the port until it ends, and no longer ----
 *
 * A started transfer gives the port back the moment it ends, not when pifDeviceReg_CheckTransfer() is
 * called: by then a read has its data in the caller's buffer and a write has sent its bytes, so holding
 * the bus any longer guards nothing and only keeps the other devices off it. What the transfer did waits
 * on the device, and pifDeviceReg_CheckTransfer() still reports it exactly once, however late it comes.
 *
 * So do not read pifI2cPort_IsHeld() or pifDeviceReg_IsBusy() as "my result is still there". They answer
 * whether a transfer is running now, which is the only thing that stops another one from starting.
 *
 * A transfer that never ends is the one case where the port stays held, and that is the point: the device
 * timeout then reports it as DRS_ERROR and act_recover frees the bus.
 *
 * It puts more weight on act_recover. The signal does not say which transfer it is for, and the next
 * transfer can now begin as soon as this one ends, so a late pifI2cPort_sigEndTransfer() from a transfer
 * that was given up on would end somebody else's. A port must make sure one cannot come.
 *
 * ---- a register device and a raw one are the same device here ----
 *
 * Most I2C slaves are register files: a byte or two of internal address, then the data. That is what iaddr
 * and isize carry, and it is why the devices on this port are PifDeviceReg devices. But isize = 0 says there
 * is no internal address at all, and then a transfer is the bare thing the bus does: the slave address, then
 * size bytes. Nothing of the register model is left in it.
 *
 * So one port serves both kinds, and the drivers in the tree show it. pif_ubx_ddc_stream reads a GPS
 * receiver's byte stream with pifDeviceReg_StartRead(p_device, 0, 0, ...) -- no register anywhere, a stream
 * over I2C. pif_pmlcd_i2c and pif_ms5611 send bare command bytes the same way. Beside them pif_mpu6500_i2c
 * and the other sensor drivers read and write registers through the same port, on the same bus.
 *
 * This is why there is no raw-bus I2C module next to this one, where SPI has pif_spi's SDT_REG device for register
 * devices and pif_sd_spi for a device that is not one. An I2C transfer carries its own framing: the slave
 * address and the start and stop around it belong to the bus, so a driver that wants raw bytes asks for a
 * transfer with no internal address and gets exactly that. An SPI transfer has no framing of its own -- the
 * chip select is the frame -- and a device such as an SD card has to hold that frame across several
 * transfers, and to clock bytes with no device selected at all. That is a different shape of port, not a
 * register layer with its address turned off, and it is why it lives in a module of its own.
 */
#ifndef PIF_I2C_H
#define PIF_I2C_H


#include "communication/pif_device_reg.h"
#include "core/pif_obj_array.h"
#if defined(PIF_COLLECT_SIGNAL) && defined(PIF_COLLECT_SIGNAL_I2C)
	#define COLLECT_SIGNAL_I2C	///< Defined when PIF_COLLECT_SIGNAL is on and PIF_COLLECT_SIGNAL_I2C is too
	#include "monitor/pif_collect_signal.h"
#endif


/**
 * @brief Answer of the port functions to a transfer.
 */
typedef enum EnPifI2cReturn
{
	IR_WAIT,		///< Started. It ends later with pifI2cPort_sigEndTransfer() or act_check.
	IR_COMPLETE,	///< Done
	IR_ERROR		///< Failed
} PifI2cReturn;

#ifdef COLLECT_SIGNAL_I2C

/**
 * @brief Signals of a port for pifI2cPort_SetCsFlag() and pifI2cPort_ResetCsFlag().
 *
 * The _IDX values index the signals, the _BIT values select them.
 */
typedef enum EnPifI2cCsFlag
{
	I2_CSF_OFF			= 0,

	I2_CSF_STATE_IDX	= 0,	///< PifDeviceRegState of the device using the port
	I2_CSF_ADDR_IDX		= 1,	///< Address of the device whose transfer started last

	I2_CSF_STATE_BIT	= 1,
	I2_CSF_ADDR_BIT		= 2,
	I2_CSF_ALL_BIT		= 3,

	I2_CSF_COUNT		= 2
} PifI2cCsFlag;

#endif	// COLLECT_SIGNAL_I2C


struct StPifI2cDevice;
typedef struct StPifI2cDevice PifI2cDevice;

struct StPifI2cPort;
typedef struct StPifI2cPort PifI2cPort;

/**
 * @brief Reads size bytes from internal address iaddr of isize bytes (0 for none) of a device.
 */
typedef PifI2cReturn (*PifActI2cRead)(PifI2cDevice *p_owner, uint32_t iaddr, uint8_t isize, uint8_t* p_data, size_t size);

/**
 * @brief Writes size bytes to internal address iaddr of isize bytes (0 for none) of a device.
 */
typedef PifI2cReturn (*PifActI2cWrite)(PifI2cDevice *p_owner, uint32_t iaddr, uint8_t isize, uint8_t* p_data, size_t size);

/**
 * @brief Optional. Starts the read that act_read does and returns without waiting for it.
 *
 * It answers IR_WAIT for a transfer it has started, and the port then ends it with
 * pifI2cPort_sigEndTransfer() or reports it with act_check. p_data stays the caller's until then.
 * A peripheral that cannot start one for this request may do the read here and answer IR_COMPLETE.
 */
typedef PifI2cReturn (*PifActI2cStartRead)(PifI2cDevice *p_owner, uint32_t iaddr, uint8_t isize, uint8_t* p_data, size_t size);

/**
 * @brief Optional. Starts the write that act_write does and returns without waiting for it, ended and
 *        reported as a read from act_start_read is. p_data must stay unchanged until then.
 */
typedef PifI2cReturn (*PifActI2cStartWrite)(PifI2cDevice *p_owner, uint32_t iaddr, uint8_t isize, uint8_t* p_data, size_t size);

/**
 * @brief Polls a transfer that one of the four transfer actions answered with IR_WAIT.
 */
typedef PifI2cReturn (*PifActI2cCheck)(PifI2cDevice *p_owner);

/**
 * @brief Stops a transfer that ran past the device timeout and frees a stuck bus.
 */
typedef void (*PifActI2cRecover)(PifI2cDevice *p_owner);

/**
 * @class StPifI2cDevice
 * @brief Describes an I2C slave device managed by a PifI2cPort instance. Its clients use &device->parent
 *        with the pifDeviceReg_ functions.
 */
struct StPifI2cDevice
{
	PifDeviceReg parent;	///< Register access of the device. Must stay the first member.

	// Public Member Variable
	uint8_t addr;			///< 7 bit slave address

	// Read-only Member Variable
	PifI2cPort *_p_port;	///< Port the device is on
};

/**
 * @class StPifI2cPort
 * @brief Owns an I2C bus context and manages registered slave devices.
 */
struct StPifI2cPort
{
	// Public Member Variable
	/// Transfers that failed, and calls the port refused because it was already held or the device still
	/// owed a result. The port counts, the application may clear it. PifSpiPort.error_count counts the same
	/// two things, so a driver that reads one reads the other the same way.
	uint16_t error_count;

	// Public Action Function
	/// Reads from a device and waits until it is over. Required: it is what a blocking transfer goes
	/// out through, and what a started one falls back to when act_start_read is missing.
	PifActI2cRead act_read;
	/// Writes to a device and waits until it is over. Required, as act_read is.
	PifActI2cWrite act_write;
	/// Optional. Reads from a device in the background, for a port that can hand the transfer to a DMA
	/// or an interrupt. Only pifDeviceReg_StartRead() uses it; a blocking read always goes to act_read.
	PifActI2cStartRead act_start_read;
	/// Optional. Writes to a device in the background, as act_start_read reads. Only
	/// pifDeviceReg_StartWrite() uses it.
	PifActI2cStartWrite act_start_write;
	/// Optional. Polled while a transfer that one of the transfer actions answered with IR_WAIT is
	/// running, for a port that cannot call pifI2cPort_sigEndTransfer() from an interrupt. It
	/// returns IR_WAIT until the transfer is over, then IR_COMPLETE or IR_ERROR.
	PifActI2cCheck act_check;
	/// Optional. Called when a transfer that one of the transfer actions answered with IR_WAIT runs
	/// past the device timeout, before the port is given back, so the port can stop the transfer and
	/// bring a stuck bus back (reset the peripheral, clock SDA free). It has to make sure the
	/// stopped transfer never calls pifI2cPort_sigEndTransfer() afterwards: the signal does not say
	/// which transfer it is for, so a late one would end the next transfer on the port instead.
	/// A port without it has to keep such a late signal from coming the same way.
	PifActI2cRecover act_recover;

	// Read-only Member Variable
	PifId _id;	///< Instance ID

	// Private Member Variable
    PifObjArray __devices;
    volatile PifI2cDevice* __use_device;
    /// The transfer holding the port came from pifDeviceReg_StartRead() or pifDeviceReg_StartWrite(), so
    /// the port is given back the moment it ends. A blocking transfer holds it from end to end instead.
    volatile BOOL __started;
#ifdef COLLECT_SIGNAL_I2C
	PifCollectSignalChannel __cs[I2_CSF_COUNT];
#endif
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initializes an I2C port object and allocates its internal device list.
 * @param p_owner Pointer to the port object to initialize.
 * @param id Logical ID assigned to the port.
 * @param device_count Maximum number of devices the port can manage.
 * @return `TRUE` if initialization succeeds, otherwise `FALSE`.
 */
BOOL pifI2cPort_Init(PifI2cPort *p_owner, PifId id, uint8_t device_count);

/**
 * @brief Releases resources owned by the I2C port.
 * @param p_owner Pointer to the initialized port object.
 */
void pifI2cPort_Clear(PifI2cPort* p_owner);

/**
 * @brief Registers a persistent I2C slave device on the port.
 * @param p_owner Pointer to the port that will own the device.
 * @param id Logical ID assigned to the new device.
 * @param addr 7-bit slave address.
 * @param p_context Context associated with the device.
 * @return Pointer to the created device, or `NULL` on failure.
 */
PifI2cDevice *pifI2cPort_AddDevice(PifI2cPort *p_owner, PifId id, uint8_t addr, PifContext *p_context);

/**
 * @brief Unregisters a device from the port.
 * @param p_owner Pointer to the port that owns the device.
 * @param p_device Pointer to the device to remove. `NULL` does nothing.
 * @return `TRUE` if the device was removed, otherwise `FALSE` with pif_error set to
 *         E_INVALID_STATE while a transfer from pifDeviceReg_StartRead() or pifDeviceReg_StartWrite() still
 *         holds the port for it. The device stays on the port then.
 */
BOOL pifI2cPort_RemoveDevice(PifI2cPort* p_owner, PifI2cDevice* p_device);

/**
 * @brief Creates a temporary device descriptor for one-off transactions. Every call returns the
 *        same descriptor, set up anew, so it is only good until the next call.
 * @param p_owner Pointer to the port that performs the transaction.
 * @param addr 7-bit slave address of the temporary target.
 * @param p_context Context associated with the temporary device.
 * @return Pointer to the temporary device descriptor, or `NULL` with pif_error set to
 *         E_INVALID_STATE while a transfer from pifDeviceReg_StartRead() or pifDeviceReg_StartWrite() made
 *         with it still holds the port.
 */
PifI2cDevice *pifI2cPort_TemporaryDevice(PifI2cPort *p_owner, uint8_t addr, PifContext *p_context);

/**
 * @brief Signals completion of an asynchronous I2C transfer. Ignored when no transfer is running,
 *        so only the first signal for a transfer counts. See act_recover about a signal that comes
 *        after a timeout.
 * @param p_owner Pointer to the port that initiated the transfer.
 * @param result Transfer result flag (`TRUE` for success, `FALSE` for error).
 */
void pifI2cPort_sigEndTransfer(PifI2cPort* p_owner, BOOL result);

/**
 * @brief Tells whether a transfer is running on the port, so that any other transfer on it would fail
 *        with E_INVALID_STATE now.
 * @details This is the port asked the question that pifDeviceReg_IsBusy() asks a device: the answer is
 *          the port's either way, because one transfer holds the whole bus. It is for a caller that has
 *          the port and no device of it to ask through -- a board bringing the bus up, or a probe
 *          deciding whether it may borrow pifI2cPort_TemporaryDevice().
 *
 *          It goes FALSE when the transfer ends, not when its result is read: a device whose transfer is
 *          over but unreported does not hold the bus.
 * @param p_owner Pointer to the port.
 * @return TRUE while the port is held, otherwise FALSE.
 */
BOOL pifI2cPort_IsHeld(PifI2cPort* p_owner);

#ifdef COLLECT_SIGNAL_I2C

/**
 * @brief Adds the selected signals of the port to pifCollectSignal as channels. They follow the
 *        transfers of every device on the port.
 * @param p_owner Pointer to the port.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to add.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifI2cPort_SetCsFlag(PifI2cPort* p_owner, uint8_t index, PifI2cCsFlag flag);

/**
 * @brief Removes the selected signals of the port from pifCollectSignal.
 * @param p_owner Pointer to the port.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to remove.
 */
void pifI2cPort_ResetCsFlag(PifI2cPort* p_owner, uint8_t index, PifI2cCsFlag flag);

#endif	// COLLECT_SIGNAL_I2C


#ifdef __cplusplus
}
#endif


#endif  // PIF_I2C_H
