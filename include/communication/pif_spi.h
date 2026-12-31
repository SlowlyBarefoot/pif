// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_spi.h
 * @brief The SPI bus itself: chip selects, bytes, and the clock of each device on it.
 *
 * SPI has no framing of its own. A chip select going low opens a conversation and its going high ends one, and
 * nothing on the wire says which. So who holds the chip select, and for how long, is not a detail of a driver:
 * it is the design of the bus, and it is what this module owns.
 *
 * A PifSpiPort is one set of wires. The platform gives it act_select to drive the chip select of one device,
 * act_transfer to move bytes with the chip selects left as they are, and act_setup, optional, to put the bus
 * in the shape one device wants before its chip select goes low. Each device on the port is a PifSpiDevice
 * carrying the clock and the mode it is to be driven at.
 *
 * ---- holding the port ----
 *
 * A device takes the port with pifSpiDevice_Take(), moves bytes with pifSpiDevice_Transfer() and drives its
 * chip select with pifSpiDevice_Select() for as long as it likes, and gives the port back with
 * pifSpiDevice_Give(). While one device holds the port, every call of another fails with E_INVALID_STATE
 * instead of cutting into its conversation.
 *
 * That is the point of the module. Two devices on one bus used to be safe only because the tasks driving them
 * never ran inside one another, which is true of a pif task and was written in a comment. Now the type says it,
 * and an interrupt that reaches for the bus mid-conversation is told no instead of quietly corrupting one.
 *
 * The device holding the port may take it again, which is what a chip framing its own conversations does
 * inside one. A call that speaks in registers may not: a register transfer is whole, so it wants the port
 * free of every device, this one included, and says E_INVALID_STATE when it is not.
 *
 * ---- the device, and the register model over it ----
 *
 * Everything on the bus is a PifSpiDevice, a chip select with a clock and a mode, and every function here
 * takes one. A device says which of two kinds it is with its _type, given once to pifSpiPort_AddDevice()
 * and never changed after.
 *
 * SDT_BUS is a chip that frames its own conversations, and such a device is a PifSpiBusDevice. An SD card is
 * one: it holds the chip select across a command, its answer and a block of data, and wants bytes clocked
 * with nothing selected at all. pif_sd_spi drives it with pifSpiDevice_Select() and pifSpiDevice_Transfer()
 * and carries none of the register machinery it would never use.
 *
 * SDT_REG is a chip that speaks in registers -- an internal address, then the data, in one chip select
 * raised and lowered for it -- which is most of them. Such a device is really a PifSpiRegDevice, a
 * PifSpiDevice with a PifDeviceReg over it, and pifSpiPort_AddDevice() still gives back the PifSpiDevice:
 * there is one handle to a device of this bus. Its driver asks pifSpiDevice_Reg() for the way down to the
 * rest of it and uses the pifDeviceReg_ functions on the reg it finds there, exactly as it would a
 * PifI2cDevice, so the same driver serves both buses. The cast from the one to the other lives in this
 * module and nowhere else.
 *
 * A device is one piece of memory with one lifetime, whichever kind it is: the port's places are the size of
 * the larger, so nothing is allocated for a register model and nothing has to be freed for one.
 *
 * None of this knows a wire. A board gives this module act_select, act_transfer and act_setup once, and
 * everything above it is told in bytes and chip selects.
 *
 * ---- the address on the wire ----
 *
 * The isize bytes of iaddr go out most significant first, then the data. That covers the one register byte
 * of a sensor and the command-and-24-bit-address of a flash alike. A chip that says read or write with a bit
 * of that address has iaddr_read_bit set for it; one whose driver already carries the bit leaves it 0.
 *
 * ---- a transfer that runs in the background ----
 *
 * act_start_transfer and act_is_busy are optional, and a port that can hand a block to a DMA gives them. The
 * device holding the port keeps holding it, with its chip select where it left it, until the transfer is
 * over -- so the bytes of one device never land in the middle of another's conversation. A port that learns
 * of the end from an interrupt says so with pifSpiPort_sigEndTransfer() and needs no act_is_busy.
 *
 * Over is over. A register transfer raises its chip select and gives the bus back the moment the last bit
 * has gone, not when pifDeviceReg_CheckTransfer() is called: by then a read has its data in the caller's
 * buffer and a write has sent its bytes, so holding the bus any longer guards nothing and only keeps the
 * other devices off it. What the transfer did waits on the device, and pifDeviceReg_CheckTransfer() still
 * reports it exactly once, however late it comes. A device of SDT_BUS is the exception, and on purpose: its
 * transfer is one turn of a conversation it holds the bus for, so it keeps the port either way.
 *
 * It puts weight on act_recover. The signal does not say which transfer it is for, and the next transfer
 * can now begin as soon as this one ends, so a late pifSpiPort_sigEndTransfer() from a transfer that was
 * given up on would end somebody else's. A port must make sure one cannot come.
 *
 * The hooks are here, on the port, and not on what sits above it, so that every device on the bus gets them
 * from one place. That is half of why this module exists.
 */
#ifndef PIF_SPI_H
#define PIF_SPI_H


#include "communication/pif_device_reg.h"
#include "core/pif_obj_array.h"
#if defined(PIF_COLLECT_SIGNAL) && defined(PIF_COLLECT_SIGNAL_SPI)
	#define COLLECT_SIGNAL_SPI	///< Defined when PIF_COLLECT_SIGNAL is on and PIF_COLLECT_SIGNAL_SPI is too
	#include "monitor/pif_collect_signal.h"
#endif


#ifdef COLLECT_SIGNAL_SPI

/**
 * @brief Signals of a port for pifSpiPort_SetCsFlag() and pifSpiPort_ResetCsFlag().
 *
 * The _IDX values index the signals, the _BIT values select them.
 */
typedef enum EnPifSpiCsFlag
{
	SP_CSF_OFF			= 0,

	SP_CSF_STATE_IDX	= 0,	///< PifSpiTransferState of the device using the port
	SP_CSF_DEVICE_IDX	= 1,	///< Id of the device whose transfer started last

	SP_CSF_STATE_BIT	= 1,
	SP_CSF_DEVICE_BIT	= 2,
	SP_CSF_ALL_BIT		= 3,

	SP_CSF_COUNT		= 2
} PifSpiCsFlag;

#endif	// COLLECT_SIGNAL_SPI


struct StPifSpiDevice;
typedef struct StPifSpiDevice PifSpiDevice;

struct StPifSpiPort;
typedef struct StPifSpiPort PifSpiPort;

/**
 * @brief What kind of thing a device on the port is, which is what says how it is driven.
 *
 * It is fixed when the device is added and never changes, and every function here that speaks in registers
 * tells the two apart by it.
 */
typedef enum EnPifSpiDeviceType
{
	/// Speaks in registers: an internal address, then the data, in one chip select. The device is really a
	/// PifSpiRegDevice, and its driver uses the pifDeviceReg_ functions on pifSpiDevice_Reg().
	SDT_REG,
	/// Frames its own conversations: it holds the chip select for as long as it likes and says in its own
	/// bytes what it is doing, as an SD card does. The device is really a PifSpiBusDevice, and its driver
	/// drives it with pifSpiDevice_Select() and pifSpiDevice_Transfer().
	SDT_BUS
} PifSpiDeviceType;

/**
 * @brief How a transfer started with pifSpiDevice_StartTransfer() stands.
 */
typedef enum EnPifSpiTransferState
{
	STS_IDLE,		///< Nothing was started
	STS_RUN,		///< Running: the port is held and the chip select is where the device left it
	STS_COMPLETE,	///< Over, and the bytes read are in the buffer
	STS_ERROR		///< The port gave it up
} PifSpiTransferState;

/**
 * @brief Drives the chip select of one device: TRUE pulls it low, FALSE lets it go high.
 *
 * Called only for the device holding the port, so a port never has to ask who is talking.
 */
typedef void (*PifActSpiSelect)(PifSpiDevice *p_owner, BOOL select);

/**
 * @brief Moves size bytes in full duplex, leaving every chip select as it is.
 *
 * p_write NULL sends 0xFF bytes, which is what a device left idle on the bus should see; p_read NULL drops
 * what comes back.
 *
 * @return FALSE when the bytes did not move -- a peripheral that timed out or reported an error. A port that
 *         cannot tell returns TRUE, and then the chip select is all the caller knows the device by.
 */
typedef BOOL (*PifActSpiTransfer)(PifSpiPort *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size);

/**
 * @brief Optional. Puts the bus in the shape one device wants: its clock and its mode.
 *
 * Called with every chip select high, so the port may stop the peripheral to change it. It is called when a
 * device takes the port and the bus is not already in the shape it asks for, so a port whose devices share
 * a clock and a mode needs none of it.
 *
 * _hz is what the device wants at most. A port picks the fastest it can make that is not faster.
 */
typedef void (*PifActSpiSetup)(PifSpiDevice *p_owner);

/**
 * @brief Optional. Starts a transfer like PifActSpiTransfer and returns without waiting for it.
 *
 * The port ends it with pifSpiPort_sigEndTransfer(), from the interrupt that ended it if it has one, or
 * reports it with act_is_busy. The buffers stay the caller's until then.
 *
 * @return FALSE when the transfer could not be started.
 */
typedef BOOL (*PifActSpiStartTransfer)(PifSpiPort *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size);

/**
 * @brief Optional. Tells whether a transfer from act_start_transfer is still running, for a port that cannot
 *        call pifSpiPort_sigEndTransfer().
 */
typedef BOOL (*PifActSpiIsBusy)(PifSpiPort *p_owner);

/**
 * @brief Optional. Stops a transfer that ran past the device timeout and frees a stuck bus.
 */
typedef void (*PifActSpiRecover)(PifSpiDevice *p_owner);


/**
 * @class StPifSpiDevice
 * @brief What every device on a PifSpiPort is, of either kind: a chip select, a clock and a mode.
 * @details This is the parent of PifSpiBusDevice and PifSpiRegDevice, and it holds only what both of them
 *          are -- the wires. What a device of one kind keeps and the other has no use for is in that kind's
 *          own structure: the state of a transfer is in PifSpiBusDevice.__transfer for the one and in
 *          PifSpiRegDevice.reg._state for the other, which is the same thing told the way its driver reads
 *          it.
 *
 *          Every function of this module takes this, and tells the two kinds apart by _type. A device is
 *          never one of these on its own: pifSpiPort_AddDevice() makes a PifSpiBusDevice or a
 *          PifSpiRegDevice and gives back the parent in it.
 */
struct StPifSpiDevice
{
	// Read-only Member Variable
	/// Clock the device is driven at, at most, from pifSpiPort_AddDevice() or pifSpiDevice_SetClock(). 0
	/// asks for nothing and leaves the bus as the last device left it, which is only right when the port
	/// drives one device or they all share a clock.
	uint32_t _hz;
	/// SPI mode 0 to 3: clock polarity and phase, from pifSpiDevice_SetMode(). 0 by default, and it reaches
	/// the bus only on a device that names a clock: _hz of 0 asks for nothing at all.
	uint8_t _mode;
	PifId _id;						///< Instance ID
	/// What kind of device this is. Given to pifSpiPort_AddDevice() and never changed after: a device of
	/// SDT_REG is a PifSpiRegDevice and one of SDT_BUS is a PifSpiBusDevice, and nothing makes it the other.
	PifSpiDeviceType _type;
	PifSpiPort *_p_port;			///< Port the device is on
	PifContext *_p_context;			///< What the port's actions tell this device by: its chip select pin, mostly

	// Private Member Variable
	BOOL __selected;				///< Chip select is low
};

/**
 * @class StPifSpiBusDevice
 * @brief A device of the bus that frames its own conversations: it holds the chip select for as long as it
 *        likes and says in its own bytes what it is doing. What pifSpiPort_AddDevice() makes of an SDT_BUS
 *        device.
 * @details An SD card is one: it holds the chip select across a command, its answer and a block of data, and
 *          wants bytes clocked with nothing selected at all. Its driver drives it with pifSpiDevice_Take(),
 *          pifSpiDevice_Select(), pifSpiDevice_Transfer() and pifSpiDevice_Give(), and watches a transfer in
 *          the background with pifSpiDevice_CheckTransfer().
 *
 *          __transfer is here and not in the parent because it is how this kind of device is asked how its
 *          transfer stands. A device that speaks in registers is asked the same question through the
 *          PifDeviceReg its driver already holds, so it would never read this one.
 */
typedef struct StPifSpiBusDevice
{
	PifSpiDevice parent;		///< The device itself. Must stay the first member.

	// Private Member Variable
	volatile PifSpiTransferState __transfer;	///< Of the transfer started with pifSpiDevice_StartTransfer()
} PifSpiBusDevice;

/**
 * @class StPifSpiRegDevice
 * @brief A device of the bus that speaks in registers: an internal address, then the data, in one chip
 *        select raised and lowered for it. What pifSpiPort_AddDevice() makes of an SDT_REG device.
 * @details The device is the first member, because that is what this is: a device of the bus with a register
 *          model laid over it. Every function of this module takes the device, so a driver holds the
 *          PifSpiDevice pifSpiPort_AddDevice() gave it and asks pifSpiDevice_Reg() for this when it wants
 *          the register access or the read bit -- the cast lives in this module and nowhere else.
 *
 *          reg is a PifDeviceReg like the one in a PifI2cDevice, so the same sensor driver serves both
 *          buses. Its context is the device it speaks through, so a driver that kept only the access gets
 *          back to the device with (PifSpiDevice *)p_reg->_p_context.
 *
 *          The device does the arbitrating: while another device holds the port, for a transfer running in
 *          the background here or for an SD card on the same wires, every transfer fails with
 *          E_INVALID_STATE without reaching the wire. What is given up here is counted on the port, in
 *          PifSpiPort.error_count.
 */
typedef struct StPifSpiRegDevice
{
	PifSpiDevice parent;		///< The device itself. Must stay the first member.

	// Public Member Variable
	PifDeviceReg reg;			///< Register access of the device, as its driver and every other bus knows it.
	/// Bit the chip tells a read from a write by, inside the internal address: set for a read and cleared
	/// for a write, as every MEMS sensor with a 7-bit register address does with 0x80. 0, the default,
	/// sends the address exactly as the driver gave it -- for a flash, whose command byte says it, or for a
	/// chip whose driver carries the bit already.
	uint32_t iaddr_read_bit;
} PifSpiRegDevice;

/**
 * @class StPifSpiPort
 * @brief One SPI bus and the devices on it. One device holds it at a time.
 */
struct StPifSpiPort
{
	// Public Member Variable
	/// Transfers that failed, and calls the port refused because it was already held or the device still
	/// owed a result. The port counts, the application may clear it. PifI2cPort.error_count counts the same
	/// two things, so a driver that reads one reads the other the same way.
	uint16_t error_count;

	// Public Action Function
	PifActSpiSelect act_select;		///< Drives a chip select. Required.
	PifActSpiTransfer act_transfer;	///< Moves bytes. Required.
	PifActSpiSetup act_setup;		///< Sets the clock and mode of a device. Optional.
	PifActSpiStartTransfer act_start_transfer;	///< Moves bytes in the background. Optional.
	PifActSpiIsBusy act_is_busy;	///< Reports a background transfer over. Optional.
	/// Optional. Called when a transfer started with act_start_transfer runs past the device timeout,
	/// before the bus is given back, so the port can stop the transfer and bring a stuck bus back. Until
	/// it has, the port goes on moving bytes into a buffer the caller is free to reuse. It has to make
	/// sure the stopped transfer never calls pifSpiPort_sigEndTransfer() afterwards: the signal does not
	/// say which transfer it is for, so a late one would end the next transfer on the port instead.
	/// A port without it has to keep such a late signal from coming the same way.
	PifActSpiRecover act_recover;

	// Read-only Member Variable
	PifId _id;						///< Instance ID

	// Private Member Variable
	PifObjArray __devices;
	volatile PifSpiDevice *__use_device;	///< Device holding the port, NULL when it is free
	/// What act_setup() last put on the bus. The bus has one clock and one mode, so the memo is the
	/// port's: a device that asks for what the last one left is already on it, and one that asks for
	/// anything else is set up again, however often it has been on before.
	uint32_t __set_hz;
	uint8_t __set_mode;
#ifdef COLLECT_SIGNAL_SPI
	PifCollectSignalChannel __cs[SP_CSF_COUNT];
#endif
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Sets a port up and allocates its device list. The actions are assigned afterwards.
 * @param p_owner Pointer to the port.
 * @param id Object id, or `PIF_ID_AUTO` to allocate automatically.
 * @param device_count How many devices the port can hold. Every place is the size of the larger kind, a
 *        whole PifSpiBusDevice or PifSpiRegDevice, whichever kind of device goes in it.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set.
 */
BOOL pifSpiPort_Init(PifSpiPort *p_owner, PifId id, uint8_t device_count);

/**
 * @brief Releases what pifSpiPort_Init() allocated.
 * @param p_owner Pointer to the port.
 */
void pifSpiPort_Clear(PifSpiPort *p_owner);

/**
 * @brief Adds a device of either kind to the port.
 *
 * It gives back a PifSpiDevice whichever kind was asked for, because that is what every function here takes.
 * An SDT_REG device is really a PifSpiRegDevice: its driver asks pifSpiDevice_Reg() for it, sets
 * iaddr_read_bit, reg.timeout and reg.max_transfer_size to what its chip wants, and keeps &...->reg for the
 * pifDeviceReg_ functions. An SDT_BUS device is nothing more than what is given back, and is driven with
 * pifSpiDevice_Select() and pifSpiDevice_Transfer().
 *
 * Either way the device is one piece of memory the port holds, so nothing of it is allocated apart and
 * pifSpiPort_RemoveDevice() takes all of it away at once.
 * @param p_owner Pointer to the port.
 * @param id Object id of the device, or `PIF_ID_AUTO`. An SDT_REG device and its register access are given
 *        the same one: it is one device, told two ways.
 * @param hz Clock the device is driven at, at most. 0 leaves whatever the port is set to.
 * @param type What kind of device it is: SDT_REG for a chip that speaks in registers, SDT_BUS for one that
 *        frames its own conversations.
 * @param p_context Kept in the device for the port's actions, which is how they tell it from the others.
 * @return Pointer to the device, or `NULL` with pif_error set.
 */
PifSpiDevice *pifSpiPort_AddDevice(PifSpiPort *p_owner, PifId id, uint32_t hz, PifSpiDeviceType type,
		PifContext *p_context);

/**
 * @brief Removes a device from the port, with the register model over it if it has one.
 *
 * A driver that kept only the PifDeviceReg gets its device back with (PifSpiDevice *)p_reg->_p_context and
 * removes that.
 * @param p_owner Pointer to the port.
 * @param p_device Device to remove. `NULL` does nothing.
 * @return `TRUE` when it was removed, otherwise `FALSE` with pif_error set to E_INVALID_STATE while it holds
 *         the port. Nothing of it is undone then, so the call can be made again once the transfer is over.
 */
BOOL pifSpiPort_RemoveDevice(PifSpiPort *p_owner, PifSpiDevice *p_device);

/**
 * @brief Hands out a device that is not on the port, for a driver probing whether its chip is there.
 * @details A probe wants to talk to a chip select before anything is known to be behind it, and it wants to
 *          leave nothing behind when it is not. So this device comes from nowhere the port keeps: the port's
 *          list is untouched, and the device stops being anybody's the moment the probe is over.
 *
 *          There is one of it in the program. A probe is a few transfers that run to the end before the
 *          driver returns, so the next probe, of another chip or another port, gets it again -- which is
 *          why the one thing it refuses is to be handed out while it still holds the port.
 *
 *          It is borrowed as a device of either kind, as pifSpiPort_AddDevice() adds one: an SDT_REG probe
 *          reads a who-am-I through pifSpiDevice_Reg(), an SDT_BUS probe talks to the chip select with
 *          pifSpiDevice_Select() and pifSpiDevice_Transfer(). Its place is the size of the larger kind, so
 *          one borrowed device serves both and there is one function for it. iaddr_read_bit is cleared on
 *          every call and the driver sets it each time. Add the chip with the driver's own Init() once the
 *          probe says it is there.
 * @param p_owner Pointer to the port.
 * @param hz Clock to probe at, or 0 to leave the bus as it stands.
 * @param type What kind of device to probe as: SDT_REG or SDT_BUS.
 * @param p_context Kept in the device for the port's actions: the chip select to probe under.
 * @return Pointer to the device, or `NULL` with pif_error set to E_INVALID_STATE when it is still in use.
 */
PifSpiDevice *pifSpiPort_TemporaryDevice(PifSpiPort *p_owner, uint32_t hz, PifSpiDeviceType type,
		PifContext *p_context);

/**
 * @brief The PifSpiRegDevice a device of SDT_REG really is: its register access and its read bit.
 *
 * pifSpiPort_AddDevice() gives back a PifSpiDevice, because that is what every function here takes, and this
 * is the way down to the rest of an SDT_REG device -- `->reg` for the pifDeviceReg_ functions and
 * `->iaddr_read_bit` for the chip's read bit. The cast is here, in this module, and not in every driver. A
 * driver asks in its Init() and keeps what it needs of it.
 * It may be wrapped around the call that adds the device, because `NULL` in gives `NULL` out with pif_error
 * left as that call set it.
 * @param p_owner Pointer to the device.
 * @return Pointer to the PifSpiRegDevice, `NULL` for `NULL`, or `NULL` with pif_error set to
 *         E_INVALID_PARAM for a device of SDT_BUS, which is not one.
 */
PifSpiRegDevice *pifSpiDevice_Reg(PifSpiDevice *p_owner);

/**
 * @brief Takes the port for a device, with every chip select left high.
 *
 * The bus is put in the shape the device asked for, so the clocks that an SD card wants before it is selected
 * at all can go out here. Taking it twice for the same device changes nothing and succeeds.
 * @param p_owner Pointer to the device.
 * @return `TRUE` when the device holds the port, otherwise `FALSE` with pif_error set to E_INVALID_STATE
 *         because another device holds it, and the port's error_count raised.
 */
BOOL pifSpiDevice_Take(PifSpiDevice *p_owner);

/**
 * @brief Lets the chip select go high and gives the port back. Doing it twice is harmless.
 *
 * A transfer still running is given up: the port keeps moving its bytes, so this is for a device that has
 * decided to stop waiting, and its buffers have to outlive the transfer all the same.
 * @param p_owner Pointer to the device.
 */
void pifSpiDevice_Give(PifSpiDevice *p_owner);

/**
 * @brief Drives the chip select of a device holding the port, taking the port for it first if it is free.
 *
 * Selecting puts the bus in the shape the device asked for before the chip select goes low, so a device may
 * change its clock or its mode between one conversation and the next.
 * @param p_owner Pointer to the device.
 * @param select TRUE pulls the chip select low, FALSE lets it go high while the port stays held.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set to E_INVALID_STATE.
 */
BOOL pifSpiDevice_Select(PifSpiDevice *p_owner, BOOL select);

/**
 * @brief Sets the clock a device is to be driven at, at most.
 *
 * It reaches the bus at once when the device holds the port with its chip select high, and otherwise at the
 * device's next chip select. Never in the middle of a conversation, where changing the clock would cut a byte
 * in two: a device that wants the new clock now deselects itself first.
 * @param p_owner Pointer to the device.
 * @param hz The clock. 0 leaves the bus as it stands.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set to E_INVALID_PARAM.
 */
BOOL pifSpiDevice_SetClock(PifSpiDevice *p_owner, uint32_t hz);

/**
 * @brief Sets the clock polarity and phase a device is to be driven with.
 *
 * It reaches the bus where pifSpiDevice_SetClock() does, and on the same terms -- but only on a device
 * whose clock is not 0, because a device that asks for no clock is left the bus as it stands.
 * @param p_owner Pointer to the device.
 * @param mode SPI mode, 0 to 3.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set to E_INVALID_PARAM.
 */
BOOL pifSpiDevice_SetMode(PifSpiDevice *p_owner, uint8_t mode);

/**
 * @brief Moves bytes for a device, as its kind is driven.
 *
 * An SDT_BUS device has to hold the port, and the bytes go out with the chip select as the device left it:
 * that is what a chip framing its own conversations wants, and nothing here opens or closes one for it.
 *
 * For an SDT_REG device this is one chip select of its own with no internal address before the bytes, for a
 * chip whose command is the bytes themselves: it takes the port, pulls the chip select low, moves the bytes
 * and gives the port back. Being one chip select it cannot be split, so size must not exceed the register
 * access's max_transfer_size when that is set. A read or write at an internal address is not this: it goes
 * through the pifDeviceReg_ functions.
 * @param p_owner Pointer to the device.
 * @param p_write Bytes to send, or `NULL` to send 0xFF.
 * @param p_read Where the bytes read go, or `NULL` to drop them.
 * @param size How many bytes. For an SDT_BUS device 0 does nothing and succeeds.
 * @return `TRUE` once the bytes have moved, otherwise `FALSE` with pif_error set to E_INVALID_PARAM for a bad
 *         request, E_INVALID_STATE when an SDT_BUS device does not hold the port, another device holds it, or
 *         an SDT_REG device finds it held at all, or E_TRANSFER_FAILED when the port says the bytes did not
 *         move. A port that cannot tell always says they did, and then `TRUE` does not say the device
 *         answered.
 */
BOOL pifSpiDevice_Transfer(PifSpiDevice *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size);

/**
 * @brief Reads a block from an internal address of an SDT_REG device with dummy bytes clocked between the
 *        address and the data, for a chip whose read command needs the bus turned around.
 *
 * This is pifDeviceReg_Read() with that one phase added, and everything else of it: the bus is held across
 * the whole read, a block longer than max_transfer_size goes in pieces of that size, and each piece is a chip
 * select of its own that sends the internal address again -- and now the dummy bytes again behind it, since a
 * piece that left them out would read its first byte out of the turnaround.
 *
 * A fast read of a serial NOR flash is the case this is here for: 0x0B and a 24-bit address, then one byte of
 * dummy cycles before the data, which is what the device asks for in exchange for several times the clock the
 * plain read command (0x03) is rated at. Dual and quad commands need more of them, and the SFDP command
 * (0x5A) needs one.
 *
 * It is on this bus and not in the register model, because the model is what every bus shares and a dummy
 * phase is not: I2C has nowhere to put one. A driver that wants it is already SPI-only.
 * @param p_owner Pointer to the device. One of SDT_BUS fails with E_INVALID_PARAM.
 * @param iaddr Internal address, the command byte included, as pifDeviceReg_Read() takes it.
 * @param isize Bytes of the internal address, at most 4.
 * @param dummy Bytes clocked out between the address and the data, at most 8. 0xFF goes out through them and
 *        what comes back is dropped. 0 makes this pifDeviceReg_Read().
 * @param p_data Where the bytes read go.
 * @param size How many bytes. 0 does nothing and succeeds.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set to E_INVALID_PARAM for a bad request,
 *         E_INVALID_STATE when the port is held, or E_TRANSFER_FAILED when the port says the bytes did not
 *         move.
 */
BOOL pifSpiDevice_ReadDummy(PifSpiDevice *p_owner, uint32_t iaddr, uint8_t isize, uint8_t dummy,
		uint8_t *p_data, size_t size);

/**
 * @brief Starts what pifSpiDevice_Transfer() does and returns without waiting for it.
 *
 * The device goes on holding the port, with its chip select where the start left it -- as the device left it
 * for an SDT_BUS device, low for an SDT_REG one -- until the transfer is over, so ask from later releases of
 * the task instead of looping here. p_write and p_read have to stay valid until then.
 *
 * An SDT_REG device gives the bus back and raises its chip select at the end of the transfer, before anyone
 * asks what it did; an SDT_BUS device holds on, because its transfer is one turn of a conversation.
 *
 * An SDT_BUS device is asked with pifSpiDevice_CheckTransfer(), an SDT_REG device with
 * pifDeviceReg_CheckTransfer() on its register access, which is the same question told the way each driver
 * reads it. On a port without act_start_transfer the bytes are moved with act_transfer and the transfer is
 * already over when this returns, and it is still reported once.
 * @param p_owner Pointer to the device.
 * @param p_write Bytes to send, or `NULL` to send 0xFF.
 * @param p_read Where the bytes read go, or `NULL` to drop them.
 * @param size How many bytes.
 * @return `TRUE` when the transfer was started, otherwise `FALSE` with pif_error set to E_INVALID_PARAM for
 *         a bad request, E_INVALID_STATE when an SDT_BUS device does not hold the port, another device holds
 *         it or one of its transfers is still running, or an SDT_REG device finds it held at all, or
 *         E_TRANSFER_FAILED when the port would not start it.
 */
BOOL pifSpiDevice_StartTransfer(PifSpiDevice *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size);

/**
 * @brief Reports how a transfer begun with pifSpiDevice_StartTransfer() stands, waiting for nothing.
 *
 * STS_COMPLETE and STS_ERROR are each reported once and leave the device idle. For an SDT_BUS device the
 * port is left held and the chip select untouched either way: what to do with a transfer that failed is for
 * the device to say.
 *
 * An SDT_REG device is asked this through pifDeviceReg_CheckTransfer() on its register access, which is
 * where its transfer state lives, and that one also gives the port back and counts an error when it ends.
 * @param p_owner Pointer to the device. One of SDT_REG fails with E_INVALID_PARAM.
 * @return STS_RUN while it runs, STS_COMPLETE or STS_ERROR when it is over, STS_IDLE when nothing was
 *         started.
 */
PifSpiTransferState pifSpiDevice_CheckTransfer(PifSpiDevice *p_owner);

/**
 * @brief Signals that the background transfer on the port is over. Called by the port, from interrupt
 *        context if that is where it learns of it.
 *
 * Only a transfer still running is ended, so a second signal for one does not overwrite how it ended, and a
 * signal arriving after the device gave the transfer up does not end the next one. A register transfer gives
 * the bus back here, so the next one may begin before its result is read: a port that cannot promise that a
 * transfer it stopped will never signal has to keep the late one from arriving some other way.
 * @param p_owner Pointer to the port.
 * @param result TRUE when the transfer succeeded, FALSE for an error.
 */
void pifSpiPort_sigEndTransfer(PifSpiPort *p_owner, BOOL result);

/**
 * @brief Tells whether any device holds the port, so that a call of another would fail now. For a register
 *        transfer that is while it runs, not until its result is read.
 * @param p_owner Pointer to the port.
 * @return TRUE while the port is held.
 */
BOOL pifSpiPort_IsHeld(PifSpiPort *p_owner);

#ifdef COLLECT_SIGNAL_SPI

/**
 * @brief Adds the selected signals of the port to pifCollectSignal as channels. They follow the
 *        transfers of every device on the port.
 * @param p_owner Pointer to the port.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to add.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifSpiPort_SetCsFlag(PifSpiPort *p_owner, uint8_t index, PifSpiCsFlag flag);

/**
 * @brief Removes the selected signals of the port from pifCollectSignal.
 * @param p_owner Pointer to the port.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to remove.
 */
void pifSpiPort_ResetCsFlag(PifSpiPort *p_owner, uint8_t index, PifSpiCsFlag flag);

#endif	// COLLECT_SIGNAL_SPI


#ifdef __cplusplus
}
#endif


#endif	// PIF_SPI_H
