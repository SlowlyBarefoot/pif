// SPDX-License-Identifier: BSD-3-Clause
//
// PixArt publishes no meaning for the registers the device has to be given before it can see anything: the
// datasheet calls them performance optimisation and leaves it there. The three lists below, the two reads
// that choose between branches of them, the arithmetic on the two registers one branch writes back, and the
// waits between them come from the Pimoroni pmw3901-python library,
// https://github.com/pimoroni/pmw3901-python.
// Copyright (c) 2018 Pimoroni Ltd. MIT; see THIRD_PARTY_NOTICES.md.
#include "sensor/flow/pif_pmw3901.h"

#include <string.h>


// Written to PMW3901_REG_POWER_UP_RESET to put the device back as it comes up.
#define PMW3901_RESET_VALUE			0x5A

// Bit 7 of the first byte of a motion burst: the device had a movement waiting.
#define PMW3901_MOTION_OCCURRED		0x80

// Registers of the movement the setup reads to throw away whatever the reset left in them:
// PMW3901_REG_MOTION and the four bytes of the two deltas behind it.
#define PMW3901_MOTION_REGS			5

// Address of a list entry that is a wait rather than a register: its value is then the wait in ms. A real
// address is 7 bits, because bit 7 of the byte on the wire says which way the data goes, so no register can
// be mistaken for this.
#define PMW3901_SEQ_WAIT			0xFF

// Entries of one of the lists below.
#define SEQ_COUNT(LIST)				(sizeof(LIST) / sizeof((LIST)[0]))


/**
 * @brief One entry of a list the setup writes: a register and what goes in it, or a wait.
 */
typedef struct
{
	uint8_t reg;	///< Register address, or PMW3901_SEQ_WAIT
	uint8_t value;	///< Value to write, or the wait in ms
} PifPmw3901Seq;


// The list up to the first of the two reads that choose what follows.
static const PifPmw3901Seq c_init_first[] =
{
	{ 0x7F, 0x00 }, { 0x55, 0x01 }, { 0x50, 0x07 },
	{ 0x7F, 0x0E }, { 0x43, 0x10 }
};

// Between the two reads.
static const PifPmw3901Seq c_init_second[] =
{
	{ 0x7F, 0x00 }, { 0x51, 0x7B },
	{ 0x50, 0x00 }, { 0x55, 0x00 }, { 0x7F, 0x0E }
};

// Written only on the branch the second read opens, before the two registers it works out go in.
static const PifPmw3901Seq c_init_tuned[] =
{
	{ 0x7F, 0x00 }, { 0x61, 0xAD }, { 0x51, 0x70 }, { 0x7F, 0x0E }
};

// The rest of it, both branches together again.
static const PifPmw3901Seq c_init_last[] =
{
	{ 0x7F, 0x00 }, { 0x61, 0xAD }, { 0x7F, 0x03 }, { 0x40, 0x00 }, { 0x7F, 0x05 },

	{ 0x41, 0xB3 }, { 0x43, 0xF1 }, { 0x45, 0x14 }, { 0x5B, 0x32 }, { 0x5F, 0x34 }, { 0x7B, 0x08 },
	{ 0x7F, 0x06 }, { 0x44, 0x1B }, { 0x40, 0xBF }, { 0x4E, 0x3F }, { 0x7F, 0x08 }, { 0x65, 0x20 },
	{ 0x6A, 0x18 },

	{ 0x7F, 0x09 }, { 0x4F, 0xAF }, { 0x5F, 0x40 }, { 0x48, 0x80 }, { 0x49, 0x80 },

	{ 0x57, 0x77 }, { 0x60, 0x78 }, { 0x61, 0x78 }, { 0x62, 0x08 }, { 0x63, 0x50 }, { 0x7F, 0x0A },
	{ 0x45, 0x60 }, { 0x7F, 0x00 }, { 0x4D, 0x11 },

	{ 0x55, 0x80 }, { 0x74, 0x21 }, { 0x75, 0x1F }, { 0x4A, 0x78 }, { 0x4B, 0x78 },

	{ 0x44, 0x08 }, { 0x45, 0x50 }, { 0x64, 0xFF }, { 0x65, 0x1F }, { 0x7F, 0x14 }, { 0x65, 0x67 },
	{ 0x66, 0x08 }, { 0x63, 0x70 }, { 0x7F, 0x15 }, { 0x48, 0x48 }, { 0x7F, 0x07 }, { 0x41, 0x0D },
	{ 0x43, 0x14 },

	{ 0x4B, 0x0E }, { 0x45, 0x0F }, { 0x44, 0x42 }, { 0x4C, 0x80 }, { 0x7F, 0x10 },

	{ 0x5B, 0x02 }, { 0x7F, 0x07 }, { 0x40, 0x41 }, { 0x70, 0x00 },
	{ PMW3901_SEQ_WAIT, PIF_PMW3901_SETUP_WAIT1_MS },

	{ 0x32, 0x44 }, { 0x7F, 0x07 }, { 0x40, 0x40 }, { 0x7F, 0x06 }, { 0x62, 0xF0 }, { 0x63, 0x00 },
	{ 0x7F, 0x0D }, { 0x48, 0xC0 }, { 0x6F, 0xD5 }, { 0x7F, 0x00 },

	{ 0x5B, 0xA0 }, { 0x4E, 0xA8 }, { 0x5A, 0x50 }, { 0x40, 0x80 },
	{ PMW3901_SEQ_WAIT, PIF_PMW3901_SETUP_WAIT2_MS },

	{ 0x7F, 0x14 }, { 0x6F, 0x1C }, { 0x7F, 0x00 }		// the last of it sets the LED of the chip pulsing
};

// What goes out while the bytes of a motion burst come back. The chip takes no notice of them, but a port
// with nothing to send clocks out 0xFF, and every published driver of this chip sends zeros.
static const uint8_t c_burst_zero[PMW3901_MOTION_BURST_SIZE] = { 0 };


/**
 * @fn _write
 * @brief Writes one register: the address with bit 7 set, then the byte, in one chip select.
 * @details The chip select is held for PIF_PMW3901_TSCLK_NCS_US after the last clock and nothing is said to
 *          the chip for PIF_PMW3901_TSWW_US after it goes high, both of which the chip asks for.
 * @param p_device Device of the chip on the port.
 * @param reg Register address.
 * @param data Value to write.
 * @return TRUE on success, otherwise FALSE with pif_error set.
 */
static BOOL _write(PifSpiDevice *p_device, uint8_t reg, uint8_t data)
{
	uint8_t buffer[2];
	PifError error;

	buffer[0] = (uint8_t)(reg | PMW3901_WRITE_BIT);
	buffer[1] = data;

	if (!pifSpiDevice_Take(p_device)) return FALSE;
	if (!pifSpiDevice_Select(p_device, TRUE)) goto fail;
	if (!pifSpiDevice_Transfer(p_device, buffer, NULL, 2)) goto fail;

	pif_Delay1us(PIF_PMW3901_TSCLK_NCS_US);
	pifSpiDevice_Select(p_device, FALSE);
	pifSpiDevice_Give(p_device);
	pif_Delay1us(PIF_PMW3901_TSWW_US);
	return TRUE;

fail:
	// Giving the bus back must not tell the caller a different story about what went wrong here.
	error = pif_error;
	pifSpiDevice_Select(p_device, FALSE);
	pifSpiDevice_Give(p_device);
	pif_error = error;
	return FALSE;
}

/**
 * @fn _read
 * @brief Reads size bytes from one register: the address with bit 7 clear, a wait, then the bytes, in one
 *        chip select.
 * @details The wait is PIF_PMW3901_TSRAD_US, which is how long the chip takes to put the data up, and it
 *          holds the CPU. The chip steps the address on by itself only for the motion burst; every other
 *          register is read one byte at a time.
 * @param p_device Device of the chip on the port.
 * @param reg Register address.
 * @param p_write Bytes to send while the data comes back, of size bytes.
 * @param p_data Receives the bytes.
 * @param size How many bytes to read.
 * @return TRUE on success, otherwise FALSE with pif_error set.
 */
static BOOL _read(PifSpiDevice *p_device, uint8_t reg, const uint8_t *p_write, uint8_t *p_data, size_t size)
{
	uint8_t addr = (uint8_t)(reg & ~PMW3901_WRITE_BIT);
	PifError error;

	if (!pifSpiDevice_Take(p_device)) return FALSE;
	if (!pifSpiDevice_Select(p_device, TRUE)) goto fail;
	if (!pifSpiDevice_Transfer(p_device, &addr, NULL, 1)) goto fail;

	pif_Delay1us(PIF_PMW3901_TSRAD_US);
	if (!pifSpiDevice_Transfer(p_device, p_write, p_data, size)) goto fail;

	pifSpiDevice_Select(p_device, FALSE);
	pifSpiDevice_Give(p_device);
	pif_Delay1us(PIF_PMW3901_TSRR_US);
	return TRUE;

fail:
	// Giving the bus back must not tell the caller a different story about what went wrong here.
	error = pif_error;
	pifSpiDevice_Select(p_device, FALSE);
	pifSpiDevice_Give(p_device);
	pif_error = error;
	return FALSE;
}

/**
 * @fn _readByte
 * @brief Reads one register.
 * @param p_device Device of the chip on the port.
 * @param reg Register address.
 * @param p_data Receives the value.
 * @return TRUE on success, otherwise FALSE with pif_error set.
 */
static BOOL _readByte(PifSpiDevice *p_device, uint8_t reg, uint8_t *p_data)
{
	static const uint8_t c_zero = 0;

	return _read(p_device, reg, &c_zero, p_data, 1);
}

/**
 * @fn _writeList
 * @brief Writes a list of the setup, waiting where it asks to be waited for.
 * @param p_device Device of the chip on the port.
 * @param p_seq The list.
 * @param count Entries of it.
 * @return TRUE on success, otherwise FALSE with pif_error set.
 */
static BOOL _writeList(PifSpiDevice *p_device, const PifPmw3901Seq *p_seq, size_t count)
{
	size_t i;

	for (i = 0; i < count; i++) {
		if (p_seq[i].reg == PMW3901_SEQ_WAIT) pif_Delay1ms(p_seq[i].value);
		else if (!_write(p_device, p_seq[i].reg, p_seq[i].value)) return FALSE;
	}
	return TRUE;
}

/**
 * @fn _writeInit
 * @brief Writes the whole of what the device has to be given before it can see anything.
 * @details The two reads in the middle of it are the device telling the setup about itself, and each opens a
 *          branch of its own. The arithmetic on the second branch is as PixArt's own sequence has it, the
 *          second test reading what the first one left: a value of 28 or less has 14 added and then, being
 *          over 28, 11 more. It looks like a mistake and is not one to correct -- it is what every driver of
 *          this chip writes, and what the device is tuned by.
 * @param p_device Device of the chip on the port.
 * @return TRUE on success, otherwise FALSE with pif_error set.
 */
static BOOL _writeInit(PifSpiDevice *p_device)
{
	uint8_t data, c1, c2;

	if (!_writeList(p_device, c_init_first, SEQ_COUNT(c_init_first))) return FALSE;

	if (!_readByte(p_device, 0x67, &data)) return FALSE;
	if (!_write(p_device, 0x48, (data & 0x80) ? 0x04 : 0x02)) return FALSE;

	if (!_writeList(p_device, c_init_second, SEQ_COUNT(c_init_second))) return FALSE;

	if (!_readByte(p_device, 0x73, &data)) return FALSE;
	if (!data) {
		if (!_readByte(p_device, 0x70, &c1)) return FALSE;
		if (!_readByte(p_device, 0x71, &c2)) return FALSE;
		if (c1 <= 28) c1 = (uint8_t)(c1 + 14);
		if (c1 > 28) c1 = (uint8_t)(c1 + 11);
		if (c1 > 0x3F) c1 = 0x3F;
		c2 = (uint8_t)((c2 * 45) / 100);

		if (!_writeList(p_device, c_init_tuned, SEQ_COUNT(c_init_tuned))) return FALSE;
		if (!_write(p_device, 0x70, c1)) return FALSE;
		if (!_write(p_device, 0x71, c2)) return FALSE;
	}

	return _writeList(p_device, c_init_last, SEQ_COUNT(c_init_last));
}

/**
 * @fn _takeMotion
 * @brief Makes a reading of the twelve bytes of a motion burst.
 * @param p_motion Receives the reading.
 * @param p_data The bytes, as they came off the wire.
 */
static void _takeMotion(PifPmw3901Motion *p_motion, const uint8_t *p_data)
{
	p_motion->motion = (p_data[0] & PMW3901_MOTION_OCCURRED) ? TRUE : FALSE;
	p_motion->observation = p_data[1];
	p_motion->delta_x = (int16_t)((uint16_t)p_data[2] | ((uint16_t)p_data[3] << 8));
	p_motion->delta_y = (int16_t)((uint16_t)p_data[4] | ((uint16_t)p_data[5] << 8));
	p_motion->squal = p_data[6];
	p_motion->raw_sum = p_data[7];
	p_motion->raw_max = p_data[8];
	p_motion->raw_min = p_data[9];
	p_motion->shutter_upper = p_data[10];
	p_motion->shutter_lower = p_data[11];

	// Few features with the shutter wide open is a surface the device cannot see: too far, too dark or too
	// smooth. The counts it gives then are noise rather than movement.
	//
	// Whether a movement was waiting is no part of that judgement. A reading with the motion bit clear is a
	// reading of a surface standing still: its counts are 0 because nothing moved, not because nothing was
	// seen, and the squal and the shutter beside them are of the surface as it is. A caller that threw those
	// away would be corrected only while it was already going somewhere, and left to its own reckoning
	// exactly when it is hovering -- which is when being told "nothing moved" is worth the most. The motion
	// field is still there for a caller that wants to know which of the two a reading was.
	p_motion->valid = !(p_motion->squal < PIF_PMW3901_SQUAL_MIN &&
			p_motion->shutter_upper == PIF_PMW3901_SHUTTER_UPPER_MAX);
}

/**
 * @fn _doTask
 * @brief Reads the movement the device has seen since the last run.
 * @param p_task Pointer to the task instance that invokes this callback.
 * @return How long before the next run, in microseconds, or 0 for the period of the task.
 */
static uint32_t _doTask(PifTask *p_task)
{
	PifPmw3901 *p_owner = p_task->_p_context;

	if (!pifPmw3901_ReadMotion(p_owner, NULL)) {
		// Reported rather than dropped. Saying nothing would leave a caller that waits on the event waiting
		// for a reading that is never coming. The reading handed over is the one before it.
		if (p_owner->__evt_read) (*p_owner->__evt_read)(p_owner, FALSE, &p_owner->_motion);
		return PIF_PMW3901_RETRY_DELAY_US;
	}

#ifdef COLLECT_SIGNAL_PMW3901
	pifCollectSignal_Put(&p_owner->__cs[PW_CSF_DELTA_X_IDX], (uint32_t)(uint16_t)p_owner->_motion.delta_x);
	pifCollectSignal_Put(&p_owner->__cs[PW_CSF_DELTA_Y_IDX], (uint32_t)(uint16_t)p_owner->_motion.delta_y);
	pifCollectSignal_Put(&p_owner->__cs[PW_CSF_SQUAL_IDX], p_owner->_motion.squal);
	pifCollectSignal_Put(&p_owner->__cs[PW_CSF_SHUTTER_IDX],
			((uint32_t)p_owner->_motion.shutter_upper << 8) | p_owner->_motion.shutter_lower);
#endif

	if (p_owner->__evt_read) (*p_owner->__evt_read)(p_owner, TRUE, &p_owner->_motion);
	return 0;
}

BOOL pifPmw3901_Detect(PifSpiPort *p_port, PifContext *p_context)
{
	PifSpiDevice *p_device;
	uint8_t product_id;

	p_device = pifSpiPort_TemporaryDevice(p_port, PMW3901_SPI_HZ, SDT_BUS, p_context);
	if (!p_device) return FALSE;
	if (!pifSpiDevice_SetMode(p_device, PMW3901_SPI_MODE)) return FALSE;

	// Only read. A chip select that turns out to hold something else is left exactly as it was found, which
	// a reset written into it would not do.
	if (!_readByte(p_device, PMW3901_REG_PRODUCT_ID, &product_id)) return FALSE;
	return product_id == PMW3901_PRODUCT_ID;
}

BOOL pifPmw3901_Init(PifPmw3901 *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_context)
{
	PifError error;
	uint8_t data;
	int i;

	if (!p_owner || !p_port) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifPmw3901));

	p_owner->_p_device = pifSpiPort_AddDevice(p_port, PIF_ID_AUTO, PMW3901_SPI_HZ, SDT_BUS, p_context);
	if (!p_owner->_p_device) return FALSE;
	if (!pifSpiDevice_SetMode(p_owner->_p_device, PMW3901_SPI_MODE)) goto fail;

	if (!_write(p_owner->_p_device, PMW3901_REG_POWER_UP_RESET, PMW3901_RESET_VALUE)) goto fail;
	pif_Delay1ms(PIF_PMW3901_RESET_DELAY_MS);

	// Whatever the reset left in the registers of the movement is not movement. Reading them empties them.
	for (i = 0; i < PMW3901_MOTION_REGS; i++) {
		if (!_readByte(p_owner->_p_device, (uint8_t)(PMW3901_REG_MOTION + i), &data)) goto fail;
	}

	if (!_writeInit(p_owner->_p_device)) goto fail;

	// Last, not first: a bus that answers every read the same way would otherwise be set up as a sensor and
	// then see nothing for ever, and the device has to have been through the list before it is one.
	if (!_readByte(p_owner->_p_device, PMW3901_REG_PRODUCT_ID, &data)) goto fail;
	if (data != PMW3901_PRODUCT_ID) {
		pif_error = E_WRONG_DATA;
		goto fail;
	}
	if (!_readByte(p_owner->_p_device, PMW3901_REG_REVISION_ID, &p_owner->_revision)) goto fail;

	// The list sets the orientation on its way past, so the device is asked what it came to rather than
	// told what it ought to be.
	if (!_readByte(p_owner->_p_device, PMW3901_REG_ORIENTATION, &p_owner->_orientation)) goto fail;

	p_owner->_id = pif_GetId(id);
	return TRUE;

fail:
	error = pif_error;
	pifPmw3901_Clear(p_owner);
	pif_error = error;
	return FALSE;
}

BOOL pifPmw3901_Clear(PifPmw3901 *p_owner)
{
#ifdef COLLECT_SIGNAL_PMW3901
	pifPmw3901_ResetCsFlag(p_owner, PIF_CS_INDEX_ALL, PW_CSF_ALL_BIT);
#endif
	if (p_owner->_p_task) {
		pifTaskManager_Remove(p_owner->_p_task);
		p_owner->_p_task = NULL;
	}
	if (p_owner->_p_device) {
		if (!pifSpiPort_RemoveDevice(p_owner->_p_device->_p_port, p_owner->_p_device)) return FALSE;
		p_owner->_p_device = NULL;
	}
	return TRUE;
}

BOOL pifPmw3901_ReadRegister(PifPmw3901 *p_owner, uint8_t reg, uint8_t *p_data)
{
	if (!p_owner || !p_owner->_p_device || !p_data || (reg & PMW3901_WRITE_BIT)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	return _readByte(p_owner->_p_device, reg, p_data);
}

BOOL pifPmw3901_WriteRegister(PifPmw3901 *p_owner, uint8_t reg, uint8_t data)
{
	if (!p_owner || !p_owner->_p_device || (reg & PMW3901_WRITE_BIT)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	return _write(p_owner->_p_device, reg, data);
}

BOOL pifPmw3901_SetOrientation(PifPmw3901 *p_owner, uint8_t orientation)
{
	if (!p_owner || !p_owner->_p_device || (orientation & ~(PMW3901_ORIENTATION_INVERT_X |
			PMW3901_ORIENTATION_INVERT_Y | PMW3901_ORIENTATION_SWAP_XY))) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!_write(p_owner->_p_device, PMW3901_REG_ORIENTATION, orientation)) return FALSE;
	p_owner->_orientation = orientation;
	return TRUE;
}

BOOL pifPmw3901_ReadMotion(PifPmw3901 *p_owner, PifPmw3901Motion *p_motion)
{
	uint8_t data[PMW3901_MOTION_BURST_SIZE];

	if (!p_owner || !p_owner->_p_device) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!_read(p_owner->_p_device, PMW3901_REG_MOTION_BURST, c_burst_zero, data,
			PMW3901_MOTION_BURST_SIZE)) return FALSE;

	_takeMotion(&p_owner->_motion, data);
	if (p_motion) *p_motion = p_owner->_motion;
	return TRUE;
}

BOOL pifPmw3901_AttachTaskForReading(PifPmw3901 *p_owner, PifId id, uint16_t read_period,
	PifEvtPmw3901Read evt_read, BOOL start, const char *name)
{
	if (!p_owner || !read_period) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_p_task = pifTaskManager_Add(id, TM_PERIOD, read_period * 1000UL, _doTask, p_owner, start);
	if (!p_owner->_p_task) return FALSE;
	p_owner->_p_task->name = name ? name : "PMW3901";

	p_owner->__evt_read = evt_read;
	return TRUE;
}

void pifPmw3901_sigReceiveMotion(PifPmw3901 *p_owner)
{
	if (!p_owner->_p_task) return;

	pifTask_SetTrigger(p_owner->_p_task, 0);
}

#ifdef COLLECT_SIGNAL_PMW3901

BOOL pifPmw3901_SetCsFlag(PifPmw3901 *p_owner, uint8_t index, PifPmw3901CsFlag flag)
{
	(void)index;
	if (flag & PW_CSF_DELTA_X_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[PW_CSF_DELTA_X_IDX], "PWX", p_owner->_id, CSVT_INTEGER,
				16, (uint32_t)(uint16_t)p_owner->_motion.delta_x)) return FALSE;
	}
	if (flag & PW_CSF_DELTA_Y_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[PW_CSF_DELTA_Y_IDX], "PWY", p_owner->_id, CSVT_INTEGER,
				16, (uint32_t)(uint16_t)p_owner->_motion.delta_y)) return FALSE;
	}
	if (flag & PW_CSF_SQUAL_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[PW_CSF_SQUAL_IDX], "PWQ", p_owner->_id, CSVT_INTEGER,
				8, p_owner->_motion.squal)) return FALSE;
	}
	if (flag & PW_CSF_SHUTTER_BIT) {
		if (!pifCollectSignal_AddChannel(&p_owner->__cs[PW_CSF_SHUTTER_IDX], "PWS", p_owner->_id, CSVT_REG,
				16, ((uint32_t)p_owner->_motion.shutter_upper << 8) | p_owner->_motion.shutter_lower))
			return FALSE;
	}
	return TRUE;
}

void pifPmw3901_ResetCsFlag(PifPmw3901 *p_owner, uint8_t index, PifPmw3901CsFlag flag)
{
	(void)index;
	if (flag & PW_CSF_DELTA_X_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[PW_CSF_DELTA_X_IDX]);
	if (flag & PW_CSF_DELTA_Y_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[PW_CSF_DELTA_Y_IDX]);
	if (flag & PW_CSF_SQUAL_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[PW_CSF_SQUAL_IDX]);
	if (flag & PW_CSF_SHUTTER_BIT) pifCollectSignal_RemoveChannel(&p_owner->__cs[PW_CSF_SHUTTER_IDX]);
}

#endif	// COLLECT_SIGNAL_PMW3901
