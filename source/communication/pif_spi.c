// SPDX-License-Identifier: BSD-3-Clause
#include "communication/pif_spi.h"

#include <stddef.h>
#include <string.h>


#define SPI_REG_IADDR_MAX	4		// Bytes of iaddr, which is a uint32_t
#define SPI_REG_DUMMY_MAX	8		// Dummy bytes a read may clock between the address and the data

/// Size of a place in the port's device list, and of the borrowed device: the larger of the two kinds, so
/// that either goes in one. Written as a MAX of them both, not as the one that is larger today, so a third
/// kind is counted here the moment it is added.
#define SPI_DEVICE_SIZE		MAX(sizeof(PifSpiBusDevice), sizeof(PifSpiRegDevice))


/**
 * @fn _reg
 * @brief The device of SDT_REG a device really is, or NULL for one of SDT_BUS.
 * @details A device is the first member of the PifSpiBusDevice or PifSpiRegDevice it was added as, so the
 *          cast down to that is the whole of it. It is checked and done here, in this file, and the drivers
 *          above are given what it returns.
 */
static PifSpiRegDevice *_reg(PifSpiDevice *p_device)
{
	if (p_device->_type != SDT_REG) return NULL;
	return (PifSpiRegDevice *)p_device;
}

/**
 * @fn _getTransfer
 * @brief How the device's transfer stands, wherever its kind keeps it.
 * @details A device of SDT_BUS keeps it in __transfer, as the state this module's own callers read. One of
 *          SDT_REG keeps it in the _state of its register access, as the state its driver reads through the
 *          pifDeviceReg_ functions. It is one thing told two ways, and these two functions are where the
 *          telling happens: nothing else in this file knows which kind holds it where.
 */
static PifSpiTransferState _getTransfer(PifSpiDevice *p_device)
{
	if (p_device->_type == SDT_BUS) return ((PifSpiBusDevice *)p_device)->__transfer;

	switch (((PifSpiRegDevice *)p_device)->reg._state) {
	case DRS_RUN:		return STS_RUN;
	case DRS_COMPLETE:	return STS_COMPLETE;
	case DRS_ERROR:		return STS_ERROR;
	default:			return STS_IDLE;
	}
}

/**
 * @fn _setTransfer
 * @brief Puts the device's transfer where its kind keeps it.
 */
static void _setTransfer(PifSpiDevice *p_device, PifSpiTransferState state)
{
#ifdef COLLECT_SIGNAL_SPI
	if (state == STS_RUN) pifCollectSignal_Put(&p_device->_p_port->__cs[SP_CSF_DEVICE_IDX], p_device->_id);
	pifCollectSignal_Put(&p_device->_p_port->__cs[SP_CSF_STATE_IDX], state);
#endif
	if (p_device->_type == SDT_BUS) {
		((PifSpiBusDevice *)p_device)->__transfer = state;
		return;
	}

	switch (state) {
	case STS_RUN:		((PifSpiRegDevice *)p_device)->reg._state = DRS_RUN;		break;
	case STS_COMPLETE:	((PifSpiRegDevice *)p_device)->reg._state = DRS_COMPLETE;	break;
	case STS_ERROR:		((PifSpiRegDevice *)p_device)->reg._state = DRS_ERROR;		break;
	default:			((PifSpiRegDevice *)p_device)->reg._state = DRS_IDLE;		break;
	}
}

/**
 * @fn _device
 * @brief The device a register access speaks through.
 * @details Nothing above this file ever drives a register access: it drives the device, which is what the
 *          access is a member of. Only the PifDeviceReg callbacks arrive from the other side, holding the
 *          access alone, and this is how they get back: the device is what pifDeviceReg_Init() was given as
 *          the context, so the way back is the context, and a driver that kept only the access reads it the
 *          same way -- (PifSpiDevice *)p_reg->_p_context.
 */
static PifSpiDevice *_device(PifDeviceReg *p_owner)
{
	return (PifSpiDevice *)p_owner->_p_context;
}


/**
 * @fn _take
 * @brief Gives the port to a device, or tells it that another one has it.
 */
static BOOL _take(PifSpiDevice *p_device)
{
	PifSpiPort *p_port = p_device->_p_port;

	if (p_port->__use_device == p_device) return TRUE;
	if (p_port->__use_device) {
		p_port->error_count++;
		pif_error = E_INVALID_STATE;
		return FALSE;
	}
	p_port->__use_device = p_device;
	return TRUE;
}

/**
 * @fn _setup
 * @brief Puts the bus in the shape the device asked for, if it is not in it already.
 *
 * Only ever called with every chip select high, which is what lets a port stop the peripheral to change the
 * clock. A device whose hz is 0 asks for nothing and leaves the port as it stands.
 */
static void _setup(PifSpiDevice *p_device)
{
	PifSpiPort *p_port = p_device->_p_port;

	if (!p_port->act_setup || !p_device->_hz) return;
	if (p_port->__set_hz == p_device->_hz && p_port->__set_mode == p_device->_mode) return;

	(*p_port->act_setup)(p_device);
	p_port->__set_hz = p_device->_hz;
	p_port->__set_mode = p_device->_mode;
}

/**
 * @fn _deselect
 * @brief Lets a chip select go high, if it is low.
 */
static void _deselect(PifSpiDevice *p_device)
{
	if (!p_device->__selected) return;
	(*p_device->_p_port->act_select)(p_device, FALSE);
	p_device->__selected = FALSE;
}

/**
 * @fn _releasePort
 * @brief Raises the chip select and gives the bus back, leaving the transfer state where it is.
 * @details pifSpiDevice_Give() is this and clearing the state as well, which is what a caller that is done
 *          with the device wants. A transfer that has just ended wants only this half: the bus is free from
 *          its last bit, while what it did waits on the device for pifDeviceReg_CheckTransfer() to report.
 */
static void _releasePort(PifSpiDevice *p_device)
{
	if (!p_device || p_device->_p_port->__use_device != p_device) return;

	_deselect(p_device);
	p_device->_p_port->__use_device = NULL;
}

/**
 * @fn _endTransfer
 * @brief Ends a transfer, and for a register device gives the bus back with it.
 * @details The chip select goes up at the last bit and not when the owner gets round to asking, because by
 *          then the hold guards nothing: a read has its data in the caller's buffer and a write has sent its
 *          bytes. A device of SDT_BUS keeps the port, since its transfer is one turn of a conversation that
 *          it holds the bus for from pifSpiDevice_Take() to pifSpiDevice_Give().
 */
static void _endTransfer(PifSpiDevice *p_device, PifSpiTransferState state)
{
	_setTransfer(p_device, state);
	if (p_device->_type != SDT_BUS) _releasePort(p_device);
}

/**
 * @fn _initDevice
 * @brief Puts a device of either kind in a place of SPI_DEVICE_SIZE, with nothing of a device that was there
 *        before it left.
 * @details The whole place is cleared, not the PifSpiDevice at the front of it: a place is reused, and a
 *          register access left in it by the device before would carry that device's ops and read bit into
 *          this one. The register access of an SDT_REG device is set up afterwards, by the caller.
 */
static void _initDevice(PifSpiDevice *p_device, PifSpiPort *p_port, PifId id, uint32_t hz,
		PifSpiDeviceType type, PifContext *p_context)
{
	memset(p_device, 0, SPI_DEVICE_SIZE);
	p_device->_id = pif_GetId(id);
	p_device->_type = type;
	p_device->_p_port = p_port;
	p_device->_p_context = p_context;
	p_device->_hz = hz;
}


/**
 * @fn _moveBytes
 * @brief Moves bytes with the chip selects as they are, for the device holding the port.
 * @details The bytes and nothing else: who holds the port and where its chip select is are settled before
 *          this is called. pifSpiDevice_Transfer() does that settling for the kind of device it is given,
 *          and the register paths in this file do it for themselves, so both end here.
 */
static BOOL _moveBytes(PifSpiDevice *p_device, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
	PifSpiPort *p_port = p_device->_p_port;

	if (!size) return TRUE;

	if (!(*p_port->act_transfer)(p_port, p_write, p_read, size)) {
		p_port->error_count++;
		pif_error = E_TRANSFER_FAILED;
		return FALSE;
	}
	return TRUE;
}

/**
 * @fn _startBytes
 * @brief Starts what _moveBytes() does and returns without waiting for it, for the device holding the port.
 *
 * A port that cannot transfer in the background moves the bytes here and now, and the transfer is already
 * over when this returns. Either way the state goes where the device's kind keeps it.
 */
static BOOL _startBytes(PifSpiDevice *p_device, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
	PifSpiPort *p_port = p_device->_p_port;

	_setTransfer(p_device, STS_RUN);
	// Nothing to move: a register write of no data is its internal address alone, which _open() has sent
	// by now. The transfer is over before it began, and no port is asked to move no bytes.
	if (!size) {
		_endTransfer(p_device, STS_COMPLETE);
		return TRUE;
	}

	if (!p_port->act_start_transfer) {
		// Moved at once: a failure is told here and now, not when the transfer is asked about.
		if (!(*p_port->act_transfer)(p_port, p_write, p_read, size)) goto fail;
		_endTransfer(p_device, STS_COMPLETE);
		return TRUE;
	}

	if (!(*p_port->act_start_transfer)(p_port, p_write, p_read, size)) goto fail;
	return TRUE;

fail:
	_setTransfer(p_device, STS_IDLE);
	p_port->error_count++;
	pif_error = E_TRANSFER_FAILED;
	return FALSE;
}

/**
 * @fn _pollTransfer
 * @brief Ends a running transfer on a port that reports the end with act_is_busy instead of signalling it.
 */
static void _pollTransfer(PifSpiDevice *p_device)
{
	PifSpiPort *p_port = p_device->_p_port;

	if (_getTransfer(p_device) != STS_RUN) return;
	if (p_port->act_is_busy && !(*p_port->act_is_busy)(p_port)) _endTransfer(p_device, STS_COMPLETE);
}

/**
 * @fn _timeoutTransfer
 * @brief Gives up on a transfer that ran past the device timeout and lets the port bring the bus
 *        back, since the transfer may still be holding it.
 * @details Without act_recover the port goes on moving the bytes of a transfer nobody is waiting for any
 *          more: into a buffer the caller is free to reuse, and towards a pifSpiPort_sigEndTransfer() that
 *          would end whichever transfer has begun by then.
 * @param p_device Pointer to the device whose transfer timed out.
 */
static void _timeoutTransfer(PifSpiDevice *p_device)
{
	PifSpiPort *p_port = p_device->_p_port;

	pif_error = E_TIMEOUT;
	if (p_port->act_recover) (*p_port->act_recover)(p_device);
}

/**
 * @fn _takeReg
 * @brief Takes the port for a register transfer, which wants it free of every device, this one included,
 *        and this device free of a result it has not reported.
 * @details pifSpiDevice_Take() lets the holder take it again, which an SDT_BUS device needs inside a
 *          conversation of its own. A port held when a register transfer begins is held by a transfer that
 *          is still running, and cutting into it would lose it.
 *
 *          The second test is about this device alone. A transfer of its own that ended gave the bus back
 *          but left what it did in the device, where it waits to be reported exactly once; a transfer
 *          begun now would write over it. The bus is free for the others, this device is not free for
 *          itself.
 */
static BOOL _takeReg(PifSpiDevice *p_device)
{
	if (p_device->_p_port->__use_device || (p_device->_type != SDT_BUS
			&& ((PifSpiRegDevice *)p_device)->reg._state != DRS_IDLE)) {
		p_device->_p_port->error_count++;
		pif_error = E_INVALID_STATE;
		return FALSE;
	}
	return pifSpiDevice_Take(p_device);
}

/**
 * @fn _countError
 * @brief Counts on the bus what went wrong in the register model. Only what the bus cannot see for itself:
 *        it counts every transfer it refused or the port gave up, so counting those again would count them
 *        twice.
 */
static void _countError(PifSpiDevice *p_device)
{
	p_device->_p_port->error_count++;
}

/**
 * @fn _open
 * @brief Pulls the chip select low and sends the internal address, if there is one, and the dummy bytes of a
 *        read after it.
 * @details The dummy bytes go out in the same transfer as the address, because that is what they are to the
 *          bus: header bytes the chip answers nothing to. A chip that needs them says so in the cycles it
 *          takes to turn a fast read command around, and what is clocked out through them it ignores.
 * @return FALSE with pif_error set when the bus would not take it.
 */
static BOOL _open(PifSpiDevice *p_device, BOOL write, uint32_t iaddr, uint8_t isize, uint8_t dummy)
{
	uint32_t read_bit = ((PifSpiRegDevice *)p_device)->iaddr_read_bit;
	uint8_t head[SPI_REG_IADDR_MAX + SPI_REG_DUMMY_MAX];
	uint8_t len = isize;
	uint8_t i;

	if (!pifSpiDevice_Select(p_device, TRUE)) return FALSE;
	// A write has no dummy phase: the bytes it sends follow its address at once.
	if (write) dummy = 0;
	if (!isize && !dummy) return TRUE;

	if (read_bit) {
		if (write) iaddr &= ~read_bit;
		else iaddr |= read_bit;
	}
	// Most significant byte first: one register byte of a sensor, or a command and a 24-bit address of a
	// flash, come out the way the chip reads them.
	for (i = 0; i < isize; i++) head[i] = (uint8_t)(iaddr >> (8 * (isize - 1 - i)));
	for (i = 0; i < dummy; i++) head[len++] = 0xFF;
	return _moveBytes(p_device, head, NULL, len);
}

/**
 * @fn _failReg
 * @brief Gives the bus back after a background transfer that will not finish. The bus has counted it.
 */
static void _failReg(PifSpiDevice *p_device)
{
	pifSpiDevice_Give(p_device);
	((PifSpiRegDevice *)p_device)->reg._state = DRS_IDLE;
	pif_error = E_TRANSFER_FAILED;
}

/**
 * @fn _transfer
 * @brief Runs a blocking read or write in pieces of max_transfer_size, each a chip select of its own with
 *        its own internal address. The bus is held across all of them, so nothing else gets between them.
 * @return TRUE on success, otherwise FALSE with pif_error set.
 */
static BOOL _transfer(PifSpiDevice *p_device, BOOL write, uint32_t iaddr, uint8_t isize, uint8_t dummy,
		uint8_t *p_data, size_t size)
{
	PifSpiRegDevice *p_reg;
	uint16_t max_size;
	size_t len, ptr;
	BOOL ok = TRUE;

	if (!p_device || !p_device->_p_port || isize > SPI_REG_IADDR_MAX || dummy > SPI_REG_DUMMY_MAX) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	p_reg = _reg(p_device);
	if (!p_reg) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!_takeReg(p_device)) return FALSE;
	max_size = p_reg->reg.max_transfer_size;

	// Each piece sends its own internal address, and its own dummy bytes behind it: the chip select ends with
	// every piece, so a piece without an address would start the device over somewhere else, and one without
	// the dummy bytes would read its first byte out of the turnaround.
	//
	// A write runs at least once, so a write with no data still sends the internal address alone (a
	// command), as the same call does on I2C. A read of nothing has nothing to ask for.
	ptr = 0;
	do {
		if (!size && !write) break;
		len = (max_size && size - ptr > max_size) ? max_size : size - ptr;
		if (!_open(p_device, write, iaddr + ptr, isize, dummy)) {
			ok = FALSE;
			break;
		}
		if (!_moveBytes(p_device, write ? p_data + ptr : NULL, write ? NULL : p_data + ptr, len)) {
			ok = FALSE;
			break;
		}
		pifSpiDevice_Select(p_device, FALSE);
		ptr += len;
	} while (ptr < size);

	pifSpiDevice_Give(p_device);
	return ok;
}

static BOOL _read(PifDeviceReg *p_owner, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
	// The register model of every bus is an address and then the data, so a read through it has no dummy
	// phase. One that needs it comes through pifSpiDevice_ReadDummy(), which only this bus has.
	return _transfer(_device(p_owner), FALSE, iaddr, isize, 0, p_data, size);
}

static BOOL _write(PifDeviceReg *p_owner, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
	return _transfer(_device(p_owner), TRUE, iaddr, isize, 0, p_data, size);
}

/**
 * @fn _startTransfer
 * @brief Takes the bus, sends the internal address, and leaves the data to the bus in the background. The
 *        bus stays held and the chip select stays low until the transfer ends, which
 *        pifDeviceReg_CheckTransfer() then reports once.
 *        A bus that cannot transfer in the background moves the bytes at once, so the transfer has already
 *        ended and given the bus back when this returns.
 *
 *        There is no dummy phase here, because the register model this implements has none: a background read
 *        that needs one would be pifSpiDevice_ReadDummy() started instead of waited for, and nothing asks for
 *        that yet.
 * @return TRUE if the transfer was started, otherwise FALSE with pif_error set.
 */
static BOOL _startTransfer(PifDeviceReg *p_owner, BOOL write, uint32_t iaddr, uint8_t isize,
		uint8_t *p_data, size_t size)
{
	PifSpiDevice *p_device = _device(p_owner);

	// The access came from the device, so its kind is not in question: these callbacks are only ever given
	// to a device of SDT_REG.
	//
	// A write of no data still sends the internal address alone, as a blocking one does.
	if (!p_device->_p_port || (!size && !write) || isize > SPI_REG_IADDR_MAX
			|| (p_owner->max_transfer_size && size > p_owner->max_transfer_size)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!_takeReg(p_device)) return FALSE;

	// Running from here, so that the chip select and the internal address of this transfer are inside it, and
	// _takeReg() turns another call away meanwhile. _startBytes() says it again at the end.
	p_owner->_state = DRS_RUN;
	p_owner->__start_time1ms = pif_cumulative_timer1ms;
	if (!_open(p_device, write, iaddr, isize, 0)) {
		_failReg(p_device);
		return FALSE;
	}
	if (!_startBytes(p_device, write ? p_data : NULL, write ? NULL : p_data, size)) {
		_failReg(p_device);
		return FALSE;
	}
	return TRUE;
}

static BOOL _startRead(PifDeviceReg *p_owner, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
	return _startTransfer(p_owner, FALSE, iaddr, isize, p_data, size);
}

static BOOL _startWrite(PifDeviceReg *p_owner, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
	return _startTransfer(p_owner, TRUE, iaddr, isize, p_data, size);
}

/**
 * @fn _checkTransfer
 * @brief Reports what the transfer of this device did, once.
 * @details The bus is not what is asked, the device is. A transfer that ended raised its chip select and
 *          gave the bus back when it ended, and by now another device may be using it; what it did waits
 *          here in the device's own state. Only a transfer still running holds the bus, which is why the
 *          timeout below is the one path that still has to give it back.
 */
static PifDeviceRegState _checkTransfer(PifDeviceReg *p_owner)
{
	PifSpiDevice *p_device = _device(p_owner);
	PifDeviceRegState state;

	if (p_owner->_state == DRS_IDLE) return DRS_IDLE;

	// _state is where a device of SDT_REG keeps its transfer, so a port that reports the end with
	// act_is_busy ends it here, in the state this function is about to read.
	_pollTransfer(p_device);
	state = p_owner->_state;
	if (state == DRS_RUN) {
		if (pif_cumulative_timer1ms - p_owner->__start_time1ms <= p_owner->timeout) return DRS_RUN;
		_timeoutTransfer(p_device);
		state = DRS_ERROR;
		_releasePort(p_device);
	}

	if (state == DRS_ERROR) _countError(p_device);
	p_owner->_state = DRS_IDLE;
	return state;
}

static BOOL _isBusy(PifDeviceReg *p_owner)
{
	PifSpiDevice *p_device = _device(p_owner);

	if (!p_device || !p_device->_p_port) return FALSE;
	return pifSpiPort_IsHeld(p_device->_p_port);
}

static const PifDeviceRegOps c_device_ops = {
	_read,
	_write,
	_startRead,
	_startWrite,
	_checkTransfer,
	_isBusy
};


BOOL pifSpiPort_Init(PifSpiPort *p_owner, PifId id, uint8_t device_count)
{
	if (!p_owner || !device_count) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifSpiPort));
	p_owner->_id = pif_GetId(id);
	// One list of devices, every place the size of the larger kind, so a device of either goes in one.
	// Nothing of a device is allocated apart, so nothing of it has to be freed when it leaves: the list
	// needs no clear event.
	if (!pifObjArray_Init(&p_owner->__devices, SPI_DEVICE_SIZE, device_count, NULL)) {
		pifSpiPort_Clear(p_owner);
		return FALSE;
	}
	return TRUE;
}

void pifSpiPort_Clear(PifSpiPort *p_owner)
{
	pifObjArray_Clear(&p_owner->__devices);
}

PifSpiDevice *pifSpiPort_AddDevice(PifSpiPort *p_owner, PifId id, uint32_t hz, PifSpiDeviceType type,
		PifContext *p_context)
{
	PifObjArrayIterator it;
	PifSpiDevice *p_device;

	if (!p_owner || (type != SDT_REG && type != SDT_BUS)) {
		pif_error = E_INVALID_PARAM;
		return NULL;
	}

	it = pifObjArray_Add(&p_owner->__devices);
	if (!it) return NULL;

	p_device = (PifSpiDevice *)it->data;
	_initDevice(p_device, p_owner, id, hz, type, p_context);
	// The same id on both: one device, told two ways. _initDevice() cleared the whole place, so the read bit
	// is 0 and nothing of the device that was here before is left in the access. The access is given the
	// device as its context, which is the way back from the one to the other; the board's own context is in
	// the device, where the port's actions read it.
	if (type == SDT_REG) {
		pifDeviceReg_Init(&((PifSpiRegDevice *)p_device)->reg, p_device->_id, p_device, &c_device_ops);
	}
	return p_device;
}

BOOL pifSpiPort_RemoveDevice(PifSpiPort *p_owner, PifSpiDevice *p_device)
{
	if (!p_device) return TRUE;

	// Removing the device that holds the port would leave the port pointing at freed memory with a chip
	// select still low.
	if (p_owner->__use_device == p_device) {
		pif_error = E_INVALID_STATE;
		return FALSE;
	}

	// The register model is a member of the device, so it leaves the port with it.
	pifObjArray_Remove(&p_owner->__devices, p_device);
	return TRUE;
}

/// The one device a probe borrows, of the larger kind so that it serves as either. It is here and not on the
/// port, so a probe leaves nothing behind on a port it found nothing on.
static union {
	PifSpiBusDevice bus;
	PifSpiRegDevice reg;
} s_temporary;

PifSpiDevice *pifSpiPort_TemporaryDevice(PifSpiPort *p_owner, uint32_t hz, PifSpiDeviceType type,
		PifContext *p_context)
{
	// Either kind lives in the one union, and the device is the first member of both of them.
	PifSpiDevice *p_device = (PifSpiDevice *)&s_temporary;

	if (!p_owner || (type != SDT_REG && type != SDT_BUS)) {
		pif_error = E_INVALID_PARAM;
		return NULL;
	}
	// Every call hands out the same device, so it cannot be cleared under a transfer it started, nor under a
	// background transfer that was started through it and never collected. _type still says what the borrow
	// before this one was, which is what says where that transfer's state is kept.
	if (p_owner->__use_device == p_device || _getTransfer(p_device) == STS_RUN) {
		pif_error = E_INVALID_STATE;
		return NULL;
	}

	_initDevice(p_device, p_owner, 0, hz, type, p_context);
	if (type == SDT_REG) pifDeviceReg_Init(&s_temporary.reg.reg, 0, p_device, &c_device_ops);
	return p_device;
}

PifSpiRegDevice *pifSpiDevice_Reg(PifSpiDevice *p_owner)
{
	PifSpiRegDevice *p_reg;

	// NULL leaves pif_error as it is, so that this may be wrapped around the call that makes the device:
	// what went wrong there is what the caller wants to hear about.
	if (!p_owner) return NULL;

	p_reg = _reg(p_owner);
	if (!p_reg) pif_error = E_INVALID_PARAM;
	return p_reg;
}

BOOL pifSpiDevice_Take(PifSpiDevice *p_owner)
{
	if (!p_owner || !p_owner->_p_port->act_select || !p_owner->_p_port->act_transfer) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!_take(p_owner)) return FALSE;

	_deselect(p_owner);
	_setup(p_owner);
	return TRUE;
}

void pifSpiDevice_Give(PifSpiDevice *p_owner)
{
	if (!p_owner || p_owner->_p_port->__use_device != p_owner) return;

	_setTransfer(p_owner, STS_IDLE);
	_releasePort(p_owner);
}

BOOL pifSpiDevice_Select(PifSpiDevice *p_owner, BOOL select)
{
	if (!p_owner || !p_owner->_p_port->act_select || !p_owner->_p_port->act_transfer) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!_take(p_owner)) return FALSE;

	if (!select) {
		_deselect(p_owner);
		return TRUE;
	}
	// Already low: selecting again would put a gap in the middle of a conversation.
	if (p_owner->__selected) return TRUE;

	_setup(p_owner);				// while the chip select is still high
	(*p_owner->_p_port->act_select)(p_owner, TRUE);
	p_owner->__selected = TRUE;
	return TRUE;
}

BOOL pifSpiDevice_SetClock(PifSpiDevice *p_owner, uint32_t hz)
{
	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_hz = hz;
	// On the bus at once when there is nothing on it to cut in two, and otherwise at the next chip select.
	if (p_owner->_p_port->__use_device == p_owner && !p_owner->__selected) _setup(p_owner);
	return TRUE;
}

BOOL pifSpiDevice_SetMode(PifSpiDevice *p_owner, uint8_t mode)
{
	if (!p_owner || mode > 3) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_mode = mode;
	// Reaches the bus where the clock does, and on the same terms.
	if (p_owner->_p_port->__use_device == p_owner && !p_owner->__selected) _setup(p_owner);
	return TRUE;
}

/**
 * @fn _regSize
 * @brief Whether a transfer of one chip select is one a device of SDT_REG will take.
 *
 * One chip select cannot be split, so what max_transfer_size allows is a limit here and not a piece size.
 */
static BOOL _regSize(PifSpiRegDevice *p_reg, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
	if (!size || (!p_write && !p_read)) return FALSE;
	return !p_reg->reg.max_transfer_size || size <= p_reg->reg.max_transfer_size;
}

BOOL pifSpiDevice_Transfer(PifSpiDevice *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
	PifSpiRegDevice *p_reg;
	BOOL ok;

	if (!p_owner) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// A device that frames its own conversations: the bytes go where its chip select already is, and it has
	// to be holding the port for that to mean anything.
	if (p_owner->_type == SDT_BUS) {
		if (p_owner->_p_port->__use_device != p_owner) {
			p_owner->_p_port->error_count++;
			pif_error = E_INVALID_STATE;
			return FALSE;
		}
		return _moveBytes(p_owner, p_write, p_read, size);
	}

	// A device that speaks in registers: one chip select of its own, with no internal address before the
	// bytes. A read or write at an internal address comes through the pifDeviceReg_ functions instead.
	p_reg = (PifSpiRegDevice *)p_owner;
	if (!p_owner->_p_port || !_regSize(p_reg, p_write, p_read, size)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!_takeReg(p_owner)) return FALSE;

	if (!pifSpiDevice_Select(p_owner, TRUE)) {
		pifSpiDevice_Give(p_owner);
		return FALSE;
	}
	ok = _moveBytes(p_owner, p_write, p_read, size);
	pifSpiDevice_Give(p_owner);
	return ok;
}

BOOL pifSpiDevice_ReadDummy(PifSpiDevice *p_owner, uint32_t iaddr, uint8_t isize, uint8_t dummy,
		uint8_t *p_data, size_t size)
{
	if (!p_owner || p_owner->_type != SDT_REG || (size && !p_data)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	return _transfer(p_owner, FALSE, iaddr, isize, dummy, p_data, size);
}

BOOL pifSpiDevice_StartTransfer(PifSpiDevice *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
	PifSpiRegDevice *p_reg;

	if (!p_owner || !size || (!p_write && !p_read)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (p_owner->_type == SDT_BUS) {
		if (p_owner->_p_port->__use_device != p_owner || _getTransfer(p_owner) == STS_RUN) {
			p_owner->_p_port->error_count++;
			pif_error = E_INVALID_STATE;
			return FALSE;
		}
		return _startBytes(p_owner, p_write, p_read, size);
	}

	// As pifSpiDevice_Transfer() does it for this kind, except that the chip select stays low and the port
	// stays held until the transfer ends, which pifDeviceReg_CheckTransfer() then reports once.
	p_reg = (PifSpiRegDevice *)p_owner;
	if (!p_owner->_p_port || !_regSize(p_reg, p_write, p_read, size)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!_takeReg(p_owner)) return FALSE;

	p_reg->reg.__start_time1ms = pif_cumulative_timer1ms;
	if (!pifSpiDevice_Select(p_owner, TRUE)) {
		_failReg(p_owner);
		return FALSE;
	}
	if (!_startBytes(p_owner, p_write, p_read, size)) {
		_failReg(p_owner);
		return FALSE;
	}
	return TRUE;
}

PifSpiTransferState pifSpiDevice_CheckTransfer(PifSpiDevice *p_owner)
{
	PifSpiTransferState state;

	// A device of SDT_REG keeps its transfer in its register access, and that is where it is asked about:
	// pifDeviceReg_CheckTransfer() reports it, and gives the port back and counts an error with it.
	if (!p_owner || p_owner->_type != SDT_BUS) {
		pif_error = E_INVALID_PARAM;
		return STS_IDLE;
	}

	_pollTransfer(p_owner);
	state = _getTransfer(p_owner);
	// Reported once: the next call finds nothing started.
	if (state == STS_COMPLETE || state == STS_ERROR) _setTransfer(p_owner, STS_IDLE);
	return state;
}

void pifSpiPort_sigEndTransfer(PifSpiPort *p_owner, BOOL result)
{
	PifSpiDevice *p_device = (PifSpiDevice *)p_owner->__use_device;

	// A register transfer gives the bus back here, so a second signal for one finds nothing holding it --
	// but one that comes after another device has begun would end that one instead. A port has to make
	// sure a transfer it gave up on can never signal.
	if (!p_device || _getTransfer(p_device) != STS_RUN) return;

	_endTransfer(p_device, result ? STS_COMPLETE : STS_ERROR);
}

BOOL pifSpiPort_IsHeld(PifSpiPort *p_owner)
{
	return p_owner && p_owner->__use_device != NULL;
}

#ifdef COLLECT_SIGNAL_SPI

BOOL pifSpiPort_SetCsFlag(PifSpiPort *p_owner, uint8_t index, PifSpiCsFlag flag)
{
	(void)index;
	if (flag & SP_CSF_STATE_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[SP_CSF_STATE_IDX], "SPS", p_owner->_id, CSVT_REG, 2,
				STS_IDLE)) return FALSE;
	}
	if (flag & SP_CSF_DEVICE_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[SP_CSF_DEVICE_IDX], "SPD", p_owner->_id, CSVT_REG, 8,
				0)) return FALSE;
	}
	return TRUE;
}

void pifSpiPort_ResetCsFlag(PifSpiPort *p_owner, uint8_t index, PifSpiCsFlag flag)
{
	(void)index;
	if (flag & SP_CSF_STATE_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[SP_CSF_STATE_IDX]);
	if (flag & SP_CSF_DEVICE_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[SP_CSF_DEVICE_IDX]);
}

#endif	// COLLECT_SIGNAL_SPI
