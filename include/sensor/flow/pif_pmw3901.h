// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_pmw3901.h
 * @brief PixArt PMW3901 optical flow sensor on SPI.
 *
 * The device looks at the surface below through a lens, compares one frame with the next and reports how far
 * the picture moved between them, in counts along two axes. It measures movement, not position and not
 * height: how far the counts are in metres depends on the height the lens is at, which something else has to
 * measure, and on the focal length of the lens. The device works from about 80mm to as far as the surface is
 * still lit and textured enough to see.
 *
 * ---- the conversation ----
 *
 * The chip is driven in registers: one byte of address, then one byte of data. Bit 7 of the address says
 * which way the data goes, and it is set for a write -- the other way round from most MEMS sensors, which
 * set it for a read. So the driver carries the bit itself and the device on the port is left with
 * iaddr_read_bit of 0.
 *
 * It is a device of SDT_BUS, and not one of SDT_REG as a chip that speaks in registers would usually be.
 * The reason is time: the chip wants 35us between the address of a read and the data of it, and a register
 * transfer sends the two back to back with nothing in between. So the driver holds the chip select itself
 * and waits in the middle, which is the whole of what the bus kind is for. Every one of those waits holds
 * the CPU (pif_Delay1us): PIF_PMW3901_TSRAD_US of them once per reading, and the rest only in the setup.
 *
 * ---- reading the movement ----
 *
 * pifPmw3901_ReadMotion() reads the motion burst, which is the twelve bytes of one reading in one chip
 * select: how far the picture moved, how many features the device could see (squal) and how long its
 * shutter was open. Reading them clears the movement in the device, so each reading is the movement since
 * the one before and a reading that is dropped is movement that is lost.
 *
 * pifPmw3901_AttachTaskForReading() does that in a task and hands each reading to the read event. A
 * platform that has the MOTION pin of the chip wired to one of its own can call
 * pifPmw3901_sigReceiveMotion() from the edge interrupt, which brings the task forward instead of leaving
 * it to its next period. The task reads whether or not the pin said anything, because a reading of no
 * movement is a reading too: it is the surface standing still.
 *
 * ---- what a reading is worth ----
 *
 * The device reports movement it cannot see as well as movement it can. A surface too far away, too dark or
 * too smooth gives counts that are noise, and the device says so in squal and in the shutter: few features
 * with the shutter wide open is nothing to fly on. PifPmw3901Motion::valid carries that judgement, and a
 * caller that integrates the counts should throw away everything else.
 *
 * What valid does not take in is whether a movement was waiting. A reading with the motion bit clear carries
 * counts of 0 because the surface stood still, and a squal and a shutter of that surface as it is: it is a
 * measurement of no movement and not a failure to measure. Gating valid on the bit would leave a caller
 * corrected only while it was already going somewhere, and on its own reckoning exactly while it hovered.
 * PifPmw3901Motion::motion is there for a caller that wants to know which of the two a reading was.
 *
 * ---- the setup ----
 *
 * The device comes up unable to do anything useful and has to be given a long list of register writes that
 * PixArt publishes no meaning for. pifPmw3901_Init() writes it. It takes about a third of a second, most of
 * it two waits the list itself asks for, and it holds the CPU throughout: it belongs in the setup of a
 * board and nowhere else.
 */
#ifndef PIF_PMW3901_H
#define PIF_PMW3901_H


#include "communication/pif_spi.h"
#include "core/pif_task_manager.h"
#if defined(PIF_COLLECT_SIGNAL) && defined(PIF_COLLECT_SIGNAL_PMW3901)
	#define COLLECT_SIGNAL_PMW3901	///< Defined when PIF_COLLECT_SIGNAL is on and PIF_COLLECT_SIGNAL_PMW3901 is too
	#include "monitor/pif_collect_signal.h"
#endif


#define PMW3901_PRODUCT_ID			0x49	///< What PMW3901_REG_PRODUCT_ID reads on a PMW3901

#define PMW3901_SPI_HZ				2000000	///< Fastest clock the chip takes
#define PMW3901_SPI_MODE			3		///< Clock polarity and phase the chip is driven with

#define PMW3901_MOTION_BURST_SIZE	12		///< Bytes of one reading, from PMW3901_REG_MOTION_BURST on

/// Bit 7 of the address, set for a write. The chip's own, so the driver sends it and the device of the port
/// carries no read bit.
#define PMW3901_WRITE_BIT			0x80

/// How long (ms) pifPmw3901_Init() leaves the chip after the reset before it says anything else to it.
#ifndef PIF_PMW3901_RESET_DELAY_MS
#define PIF_PMW3901_RESET_DELAY_MS	20
#endif

/// Wait (us) between the address of a read and the data of it, which the chip needs to put the data up. The
/// datasheet's tSRAD, and tSRAD-MOT, which is the same, before the bytes of a motion burst.
#ifndef PIF_PMW3901_TSRAD_US
#define PIF_PMW3901_TSRAD_US		35
#endif

/// How long (us) the chip select stays low after the last clock of a write. The datasheet's tSCLK-NCS.
#ifndef PIF_PMW3901_TSCLK_NCS_US
#define PIF_PMW3901_TSCLK_NCS_US	35
#endif

/// Wait (us) after a write before anything else is said to the chip. The datasheet's tSWW and tSWR, the
/// longer of which this is.
#ifndef PIF_PMW3901_TSWW_US
#define PIF_PMW3901_TSWW_US			45
#endif

/// Wait (us) after a read before anything else is said to the chip. The datasheet's tSRW and tSRR.
#ifndef PIF_PMW3901_TSRR_US
#define PIF_PMW3901_TSRR_US			20
#endif

/// Fewest features (PifPmw3901Motion::squal) a reading may be made of and still be worth something, when
/// the shutter is at PIF_PMW3901_SHUTTER_UPPER_MAX as well.
#ifndef PIF_PMW3901_SQUAL_MIN
#define PIF_PMW3901_SQUAL_MIN		0x19
#endif

/// The shutter wide open (PifPmw3901Motion::shutter_upper): the device is taking in all the light it can,
/// which with few features is a surface it cannot see.
#ifndef PIF_PMW3901_SHUTTER_UPPER_MAX
#define PIF_PMW3901_SHUTTER_UPPER_MAX	0x1F
#endif

/// The two waits the setup list asks for, in ms, in the order it asks for them. They are the device's own
/// and there is no reason to change them on a board; a host test, where nothing advances the clock while
/// pif_Delay1ms() holds it, sets them to 0.
#ifndef PIF_PMW3901_SETUP_WAIT1_MS
#define PIF_PMW3901_SETUP_WAIT1_MS	10
#endif
#ifndef PIF_PMW3901_SETUP_WAIT2_MS
#define PIF_PMW3901_SETUP_WAIT2_MS	240
#endif

/// How long to leave the device before a reading that failed is tried again. A chip that did not answer is
/// unlikely to answer on the next period, so the task waits rather than spinning on it.
#ifndef PIF_PMW3901_RETRY_DELAY_US
#define PIF_PMW3901_RETRY_DELAY_US	100000UL
#endif


/**
 * @brief Registers of the device. Only the ones a driver needs are named: the list the setup writes is
 *        addresses and nothing else, and it is in the source.
 */
typedef enum EnPifPmw3901Reg
{
	PMW3901_REG_PRODUCT_ID			= 0x00,	///< 0x49 on a PMW3901
	PMW3901_REG_REVISION_ID			= 0x01,	///< Revision of the part, 0x00 or 0x01
	PMW3901_REG_MOTION				= 0x02,	///< Bit 7 is set while a movement is waiting to be read
	PMW3901_REG_DELTA_X_L			= 0x03,	///< Movement along x since the last read, low byte
	PMW3901_REG_DELTA_X_H			= 0x04,
	PMW3901_REG_DELTA_Y_L			= 0x05,	///< Movement along y since the last read, low byte
	PMW3901_REG_DELTA_Y_H			= 0x06,
	PMW3901_REG_SQUAL				= 0x07,	///< Features the device could see in the frame
	PMW3901_REG_MOTION_BURST		= 0x16,	///< First of the PMW3901_MOTION_BURST_SIZE bytes of one reading
	PMW3901_REG_POWER_UP_RESET		= 0x3A,	///< 0x5A puts the device back as it comes up
	PMW3901_REG_ORIENTATION			= 0x5B	///< Which way the axes of the device run, PifPmw3901Orientation
} PifPmw3901Reg;

/**
 * @brief Bits of PMW3901_REG_ORIENTATION, for pifPmw3901_SetOrientation().
 *
 * The axes are swapped first and turned round after, so the two together give any of the four ways round
 * the chip can be mounted and the mirror of each.
 */
typedef enum EnPifPmw3901Orientation
{
	PMW3901_ORIENTATION_NONE		= 0x00,	///< The axes as the chip has them
	PMW3901_ORIENTATION_INVERT_X	= 0x20,	///< x counts the other way
	PMW3901_ORIENTATION_INVERT_Y	= 0x40,	///< y counts the other way
	PMW3901_ORIENTATION_SWAP_XY		= 0x80	///< x and y change places, before either is turned round
} PifPmw3901Orientation;

#ifdef COLLECT_SIGNAL_PMW3901

/**
 * @brief Signals of a PMW3901 for pifPmw3901_SetCsFlag() and pifPmw3901_ResetCsFlag().
 *
 * The _IDX values index the signals, the _BIT values select them.
 */
typedef enum EnPifPmw3901CsFlag
{
	PW_CSF_OFF				= 0,

	PW_CSF_DELTA_X_IDX		= 0,	///< Movement along x of the reading, in counts
	PW_CSF_DELTA_Y_IDX		= 1,	///< Movement along y of the reading, in counts
	PW_CSF_SQUAL_IDX		= 2,	///< Features the reading was made of
	PW_CSF_SHUTTER_IDX		= 3,	///< Shutter of the reading, the two bytes as one

	PW_CSF_DELTA_X_BIT		= 1,
	PW_CSF_DELTA_Y_BIT		= 2,
	PW_CSF_SQUAL_BIT		= 4,
	PW_CSF_SHUTTER_BIT		= 8,
	PW_CSF_ALL_BIT			= 15,

	PW_CSF_COUNT			= 4
} PifPmw3901CsFlag;

#endif	// COLLECT_SIGNAL_PMW3901


/**
 * @class StPifPmw3901Motion
 * @brief One reading, as pifPmw3901_ReadMotion() takes it out of the device.
 */
typedef struct StPifPmw3901Motion
{
	/// How far the picture moved along x since the last reading, in counts. The axes are the chip's, as
	/// pifPmw3901_SetOrientation() left them.
	int16_t delta_x;
	int16_t delta_y;			///< The same along y
	uint8_t squal;				///< Features the device could see in the frame. Few means little to go on.
	uint8_t shutter_upper;		///< How long the shutter was open, high byte
	uint8_t shutter_lower;		///< Low byte
	uint8_t raw_sum;			///< Brightness of the frame, as the sum of its pixels
	uint8_t raw_max;			///< Brightest pixel of the frame
	uint8_t raw_min;			///< Darkest pixel
	uint8_t observation;		///< What the device makes of its own state. Read by the chip's own diagnostics.
	BOOL motion;				///< TRUE when the device had a movement waiting, from bit 7 of the first byte
	/// TRUE when the reading is worth something: it was not made of too few features with the shutter wide
	/// open. FALSE means the surface is too far, too dark or too smooth, and the counts are noise rather
	/// than movement. A reading with no movement waiting is valid all the same -- its counts are 0 because
	/// the surface stood still, which is a measurement and not a failure. motion is what tells the two apart.
	BOOL valid;
} PifPmw3901Motion;

struct StPifPmw3901;
typedef struct StPifPmw3901 PifPmw3901;

/**
 * @brief Reports a reading the task took.
 * @param p_owner Pointer to the owner instance.
 * @param result TRUE when the reading was taken; FALSE when one of its transfers failed, in which case
 *        p_motion carries the reading before it rather than a new one.
 * @param p_motion The reading, also left in _motion. It stays valid only for the call.
 */
typedef void (*PifEvtPmw3901Read)(PifPmw3901 *p_owner, BOOL result, const PifPmw3901Motion *p_motion);


/**
 * @class StPifPmw3901
 * @brief PixArt PMW3901 optical flow sensor.
 */
struct StPifPmw3901
{
	// Read-only Member Variable
	PifId _id;					///< Instance ID
	PifSpiDevice *_p_device;	///< Device of the sensor on the SPI port
	PifTask *_p_task;			///< Reading task, or NULL
	PifPmw3901Motion _motion;	///< The reading taken last
	uint8_t _orientation;		///< What PMW3901_REG_ORIENTATION was last set to
	uint8_t _revision;			///< Revision of the part, as PMW3901_REG_REVISION_ID read at the setup

	// Private Member Variable
#ifdef COLLECT_SIGNAL_PMW3901
	PifCollectSignalChannel __cs[PW_CSF_COUNT];
#endif

	// Private Event Function
	PifEvtPmw3901Read __evt_read;
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Tells whether a PMW3901 answers on a chip select, by reading its product ID.
 * @details Nothing is added to the port and nothing is written to the chip: the probe runs on a device of
 *          its own that is gone when it returns, and it only reads, so a chip select that turns out to hold
 *          something else is left exactly as it was found.
 * @param p_port Port the chip would be on.
 * @param p_context What the port's actions tell the chip by: its chip select pin, mostly.
 * @return TRUE when a PMW3901 answered, otherwise FALSE.
 */
BOOL pifPmw3901_Detect(PifSpiPort *p_port, PifContext *p_context);

/**
 * @brief Adds the chip to the port and sets it up: it resets the device, walks the list of register writes
 *        the device needs before it can see anything, and checks the product ID.
 * @details It holds the CPU for about PIF_PMW3901_RESET_DELAY_MS plus the quarter of a second the list
 *          itself asks for, and nothing else runs meanwhile, so it belongs in the setup of a board.
 *
 *          The chip select is the driver's from here to pifPmw3901_Clear(), and what the chip wants of the
 *          bus -- its clock, its mode -- is set here, because that is the chip's and not the board's.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param p_port Port the chip is on. It must have room for one more device.
 * @param p_context What the port's actions tell the chip by: its chip select pin, mostly.
 * @return TRUE on success, FALSE on failure, with pif_error set to E_WRONG_DATA when the product ID is not
 *         the one of a PMW3901.
 */
BOOL pifPmw3901_Init(PifPmw3901 *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_context);

/**
 * @brief Removes the reading task of the sensor, if any, and its device from the port. The device is left
 *        as it is and goes on looking at the surface.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE when the device was given back, otherwise FALSE with pif_error set to E_INVALID_STATE while
 *         a transfer of this device still holds the port. Nothing is torn down then, so the call can be
 *         made again once the transfer is over.
 */
BOOL pifPmw3901_Clear(PifPmw3901 *p_owner);

/**
 * @brief Reads one register of the device.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register address, 0x00 to 0x7F.
 * @param p_data Receives the value.
 * @return TRUE on success, otherwise FALSE with pif_error set.
 */
BOOL pifPmw3901_ReadRegister(PifPmw3901 *p_owner, uint8_t reg, uint8_t *p_data);

/**
 * @brief Writes one register of the device.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register address, 0x00 to 0x7F.
 * @param data Value to write.
 * @return TRUE on success, otherwise FALSE with pif_error set.
 */
BOOL pifPmw3901_WriteRegister(PifPmw3901 *p_owner, uint8_t reg, uint8_t data);

/**
 * @brief Says which way the axes of the device run, so that the counts come out along the axes of the
 *        aircraft however the chip is mounted. The axes are swapped first and turned round after.
 * @param p_owner Pointer to the owner instance.
 * @param orientation Bits of PifPmw3901Orientation, or PMW3901_ORIENTATION_NONE for the chip's own axes.
 * @return TRUE on success, otherwise FALSE with pif_error set.
 */
BOOL pifPmw3901_SetOrientation(PifPmw3901 *p_owner, uint8_t orientation);

/**
 * @brief Reads one motion burst: the movement since the last reading, with what the device could see while
 *        it measured it.
 * @details Reading it clears the movement in the device, so each reading is the movement since the one
 *          before and a reading that is dropped is movement that is lost.
 * @param p_owner Pointer to the owner instance.
 * @param p_motion Receives the reading, or NULL to leave it in _motion alone.
 * @return TRUE on success, otherwise FALSE with pif_error set. The reading is left in _motion either way,
 *         and on a failure it is the one before.
 */
BOOL pifPmw3901_ReadMotion(PifPmw3901 *p_owner, PifPmw3901Motion *p_motion);

/**
 * @brief Adds a task that reads the movement every read_period ms and hands each reading to evt_read.
 * @details It reads whether or not the device says there was movement, because a reading of no movement is
 *          a reading too. The period is what the counts are measured over, so a caller that turns them into
 *          a speed wants it even rather than short.
 * @param p_owner Pointer to the owner instance.
 * @param id Task ID, or PIF_ID_AUTO.
 * @param read_period Period of the reading in ms.
 * @param evt_read Gets each reading. May be NULL, which reads the movement and throws it away.
 * @param start Set to TRUE to start the task immediately.
 * @param name Name of the task. If NULL, "PMW3901" is used.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifPmw3901_AttachTaskForReading(PifPmw3901 *p_owner, PifId id, uint16_t read_period,
	PifEvtPmw3901Read evt_read, BOOL start, const char *name);

/**
 * @brief Brings the reading task forward to now instead of leaving it to its next period. Call it from the
 *        edge interrupt of the pin the MOTION output of the chip is wired to, on its falling edge.
 * @details The task reads the device whenever it runs, so a spurious edge costs a reading of no movement
 *          and nothing else.
 * @param p_owner Pointer to the owner instance.
 */
void pifPmw3901_sigReceiveMotion(PifPmw3901 *p_owner);

#ifdef COLLECT_SIGNAL_PMW3901

/**
 * @brief Adds the selected signals of the sensor to pifCollectSignal as channels.
 * @param p_owner Pointer to the sensor instance.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to add.
 * @return TRUE on success, otherwise FALSE.
 */
BOOL pifPmw3901_SetCsFlag(PifPmw3901 *p_owner, uint8_t index, PifPmw3901CsFlag flag);

/**
 * @brief Removes the selected signals of the sensor from pifCollectSignal.
 * @param p_owner Pointer to the sensor instance.
 * @param index Device of the instance for a module that controls several, as PifSolenoid; PIF_CS_INDEX_ALL
 *        or any value from its count on for all. Ignored by a module of one device.
 * @param flag Bit mask of the signals to remove.
 */
void pifPmw3901_ResetCsFlag(PifPmw3901 *p_owner, uint8_t index, PifPmw3901CsFlag flag);

#endif	// COLLECT_SIGNAL_PMW3901

#ifdef __cplusplus
}
#endif


#endif	// PIF_PMW3901_H
