// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_rc522.h
 * @brief NXP MFRC522 contactless reader for ISO/IEC 14443 Type A cards, as found on the RC522 board.
 *
 * pif_rc522_spi and pif_rc522_i2c attach the device; this module holds everything above the bus: the
 * register map of the datasheet, the transceive engine with its CRC_A unit, the ISO/IEC 14443-3 Type A
 * anticollision loop, and the MIFARE Classic and Ultralight commands. A task may poll for a card and
 * report it with evt_detect.
 *
 * Every function here holds the CPU while it talks to the card: a transceive waits for the answer or for
 * the timer of the chip to run out, which is 25 ms with the setup of pifRc522_Config(). The detect task
 * is written for that: give it a period well above the time one poll takes.
 */
#ifndef PIF_RC522_H
#define PIF_RC522_H


#include "communication/pif_device_reg.h"
#include "core/pif_task_manager.h"


#define PIF_RC522_FIFO_SIZE			64	///< Bytes of the FIFO of the chip
#define PIF_RC522_MAX_UID_SIZE		10	///< Longest UID, a triple size one
#define PIF_RC522_KEY_SIZE			6	///< Bytes of a MIFARE Classic key
#define PIF_RC522_BLOCK_SIZE		16	///< Bytes of a MIFARE Classic block
/// Bytes a block read gives back: the block and its CRC_A
#define PIF_RC522_READ_SIZE			(PIF_RC522_BLOCK_SIZE + 2)

/// How long a transceive waits for the chip, in ms. Above the 25 ms the timer of the chip is set to, so
/// that the timer, not this, ends a transceive that no card answers.
#ifndef PIF_RC522_COMM_TIMEOUT_MS
#define PIF_RC522_COMM_TIMEOUT_MS	40
#endif

/// How long the CRC_A unit is given, in ms. It takes at most some tens of us.
#ifndef PIF_RC522_CRC_TIMEOUT_MS
#define PIF_RC522_CRC_TIMEOUT_MS	10
#endif


/**
 * @brief Register addresses, named as in the datasheet. The SPI address byte is built from these by
 *        pif_rc522_spi, so they are the plain addresses, not shifted.
 */
typedef enum EnPifRc522Reg
{
	// Page 0: Command and status
	RC522_REG_COMMAND			= 0x01,	///< Starts and stops command execution
	RC522_REG_COM_I_EN			= 0x02,	///< Interrupt request enables
	RC522_REG_DIV_I_EN			= 0x03,	///< Interrupt request enables
	RC522_REG_COM_IRQ			= 0x04,	///< Interrupt request bits
	RC522_REG_DIV_IRQ			= 0x05,	///< Interrupt request bits
	RC522_REG_ERROR				= 0x06,	///< Error bits of the command run last
	RC522_REG_STATUS1			= 0x07,	///< Status of the CRC unit and the timer
	RC522_REG_STATUS2			= 0x08,	///< Status of the receiver and the transmitter
	RC522_REG_FIFO_DATA			= 0x09,	///< Input and output of the FIFO
	RC522_REG_FIFO_LEVEL		= 0x0A,	///< Bytes in the FIFO
	RC522_REG_WATER_LEVEL		= 0x0B,	///< Level for the FIFO underflow and overflow warnings
	RC522_REG_CONTROL			= 0x0C,	///< Miscellaneous control bits
	RC522_REG_BIT_FRAMING		= 0x0D,	///< Framing of the bits at the end of a frame
	RC522_REG_COLL				= 0x0E,	///< First bit collision of a received frame

	// Page 1: Command
	RC522_REG_MODE				= 0x11,	///< Transmit and receive settings
	RC522_REG_TX_MODE			= 0x12,	///< Transmit data rate and framing
	RC522_REG_RX_MODE			= 0x13,	///< Receive data rate and framing
	RC522_REG_TX_CONTROL		= 0x14,	///< Antenna drivers TX1 and TX2
	RC522_REG_TX_ASK			= 0x15,	///< Modulation of the transmitter
	RC522_REG_TX_SEL			= 0x16,	///< Source of the antenna drivers
	RC522_REG_RX_SEL			= 0x17,	///< Receiver settings
	RC522_REG_RX_THRESHOLD		= 0x18,	///< Thresholds of the decoder
	RC522_REG_DEMOD				= 0x19,	///< Demodulator settings
	RC522_REG_MF_TX				= 0x1C,	///< Settings of the ISO/IEC 14443 transmitter
	RC522_REG_MF_RX				= 0x1D,	///< Settings of the ISO/IEC 14443 receiver
	RC522_REG_SERIAL_SPEED		= 0x1F,	///< Speed of the serial UART interface

	// Page 2: Configuration
	RC522_REG_CRC_RESULT_H		= 0x21,	///< High byte of the CRC_A result
	RC522_REG_CRC_RESULT_L		= 0x22,	///< Low byte of the CRC_A result
	RC522_REG_MOD_WIDTH			= 0x24,	///< Width of the modulation
	RC522_REG_RF_CFG			= 0x26,	///< Gain of the receiver
	RC522_REG_GS_N				= 0x27,	///< Conductance of the antenna drivers
	RC522_REG_CW_GS_P			= 0x28,	///< Conductance of the p-driver, unmodulated
	RC522_REG_MOD_GS_P			= 0x29,	///< Conductance of the p-driver, modulated
	RC522_REG_T_MODE			= 0x2A,	///< Timer settings, high bits of the prescaler
	RC522_REG_T_PRESCALER		= 0x2B,	///< Low bits of the prescaler
	RC522_REG_T_RELOAD_H		= 0x2C,	///< High byte of the timer reload value
	RC522_REG_T_RELOAD_L		= 0x2D,	///< Low byte of the timer reload value
	RC522_REG_T_COUNTER_VAL_H	= 0x2E,	///< High byte of the timer
	RC522_REG_T_COUNTER_VAL_L	= 0x2F,	///< Low byte of the timer

	// Page 3: Test
	RC522_REG_TEST_SEL1			= 0x31,	///< General test signals
	RC522_REG_TEST_SEL2			= 0x32,	///< General test signals
	RC522_REG_TEST_PIN_EN		= 0x33,	///< Output drivers of the test pins
	RC522_REG_TEST_PIN_VALUE	= 0x34,	///< Values of the test pins
	RC522_REG_TEST_BUS			= 0x35,	///< Status of the internal test bus
	RC522_REG_AUTO_TEST			= 0x36,	///< Self test
	RC522_REG_VERSION			= 0x37,	///< Software version
	RC522_REG_ANALOG_TEST		= 0x38,	///< Pins AUX1 and AUX2
	RC522_REG_TEST_DAC1			= 0x39,	///< Value of TestDAC1
	RC522_REG_TEST_DAC2			= 0x3A,	///< Value of TestDAC2
	RC522_REG_TEST_ADC			= 0x3B	///< Value of the ADC
} PifRc522Reg;


/**
 * @brief Commands of the chip, written to RC522_REG_COMMAND.
 */
typedef enum EnPifRc522Command
{
	RC522_CMD_IDLE					= 0x00,	///< Stops the command running
	RC522_CMD_MEM					= 0x01,	///< Stores 25 bytes of the FIFO in the internal buffer
	RC522_CMD_GENERATE_RANDOM_ID	= 0x02,	///< Makes a 10 byte random ID
	RC522_CMD_CALC_CRC				= 0x03,	///< Runs the CRC_A unit over the FIFO
	RC522_CMD_TRANSMIT				= 0x04,	///< Sends the FIFO
	RC522_CMD_NO_CMD_CHANGE			= 0x07,	///< Changes other bits of the register without touching the command
	RC522_CMD_RECEIVE				= 0x08,	///< Receives into the FIFO
	RC522_CMD_TRANSCEIVE			= 0x0C,	///< Sends the FIFO, then receives into it
	RC522_CMD_MF_AUTHENT			= 0x0E,	///< MIFARE Classic authentication
	RC522_CMD_SOFT_RESET			= 0x0F	///< Resets the chip
} PifRc522Command;


/** @name RC522 COMMAND(0x01) register
 *  @{
 */
#define RC522_CMD_COMMAND_MASK		0x0F	///< Mask of the command field
#define RC522_CMD_POWER_DOWN_MASK	0x10	///< Soft power down. Cleared by the chip when a reset is over.
#define RC522_CMD_RCV_OFF_MASK		0x20	///< Turns the analog part of the receiver off
/** @} */

/** @name RC522 COM_IRQ(0x04) register
 *  @{
 */
#define RC522_COM_IRQ_TIMER_MASK	0x01	///< The timer ran down to 0
#define RC522_COM_IRQ_ERR_MASK		0x02	///< A bit of the error register went up
#define RC522_COM_IRQ_LO_ALERT_MASK	0x04	///< The FIFO is below the water level
#define RC522_COM_IRQ_HI_ALERT_MASK	0x08	///< The FIFO is above the water level
#define RC522_COM_IRQ_IDLE_MASK		0x10	///< A command ended on its own
#define RC522_COM_IRQ_RX_MASK		0x20	///< A frame was received
#define RC522_COM_IRQ_TX_MASK		0x40	///< A frame was sent
#define RC522_COM_IRQ_SET1_MASK		0x80	///< Written: 1 sets the bits in the write, 0 clears them
#define RC522_COM_IRQ_ALL_MASK		0x7F	///< Every request bit, to clear them all in one write
/** @} */

/** @name RC522 DIV_IRQ(0x05) register
 *  @{
 */
#define RC522_DIV_IRQ_CRC_MASK		0x04	///< The CRC_A unit is done
#define RC522_DIV_IRQ_MFIN_ACT_MASK	0x10	///< An edge came in on MFIN
#define RC522_DIV_IRQ_SET2_MASK		0x80	///< Written: 1 sets the bits in the write, 0 clears them
/** @} */

/** @name RC522 ERROR(0x06) register
 *  @{
 */
#define RC522_ERR_PROTOCOL_MASK		0x01	///< The frame did not follow the protocol
#define RC522_ERR_PARITY_MASK		0x02	///< A parity bit was wrong
#define RC522_ERR_CRC_MASK			0x04	///< The CRC_A of the frame was wrong
#define RC522_ERR_COLL_MASK			0x08	///< Two cards answered at once
#define RC522_ERR_BUFFER_OVFL_MASK	0x10	///< The FIFO had no room left
#define RC522_ERR_TEMP_MASK			0x40	///< The chip is too hot and shut its drivers down
#define RC522_ERR_WR_MASK			0x80	///< A register was written while it may not be
/// Errors that make the answer worthless, whatever came into the FIFO
#define RC522_ERR_FATAL_MASK		(RC522_ERR_PROTOCOL_MASK | RC522_ERR_PARITY_MASK | RC522_ERR_BUFFER_OVFL_MASK)
/** @} */

/** @name RC522 STATUS2(0x08) register
 *  @{
 */
#define RC522_S2_MODEM_STATE_MASK		0x07	///< State of the modem
#define RC522_S2_MF_CRYPTO1_ON_MASK		0x08	///< The MIFARE Classic cipher is running
#define RC522_S2_I2C_FORCE_HS_MASK		0x40	///< I2C high speed mode
#define RC522_S2_TEMP_SENS_CLEAR_MASK	0x80	///< Clears the temperature error
/** @} */

/** @name RC522 FIFO_LEVEL(0x0A) register
 *  @{
 */
#define RC522_FL_LEVEL_MASK			0x7F	///< Bytes in the FIFO
#define RC522_FL_FLUSH_BUFFER_MASK	0x80	///< Written 1: empties the FIFO and clears the error bits
/** @} */

/** @name RC522 CONTROL(0x0C) register
 *  @{
 */
#define RC522_CTRL_RX_LAST_BITS_MASK	0x07	///< Valid bits of the last byte received, 0 for all 8
#define RC522_CTRL_T_START_NOW_MASK		0x40	///< Starts the timer
#define RC522_CTRL_T_STOP_NOW_MASK		0x80	///< Stops the timer
/** @} */

/** @name RC522 BIT_FRAMING(0x0D) register
 *  @{
 */
#define RC522_BF_TX_LAST_BITS_MASK	0x07	///< Bits of the last byte to send, 0 for all 8
#define RC522_BF_RX_ALIGN_MASK		0x70	///< Bit the first byte received is put at
#define RC522_BF_START_SEND_MASK	0x80	///< Starts sending with RC522_CMD_TRANSCEIVE
/** @} */

/** @name RC522 COLL(0x0E) register
 *  @{
 */
#define RC522_COLL_POS_MASK				0x1F	///< Bit of the first collision, 0 meaning the 32nd
#define RC522_COLL_POS_NOT_VALID_MASK	0x20	///< No collision was found
#define RC522_COLL_VALUES_AFTER_MASK 	0x80	///< 0 clears the bits received after a collision
/** @} */

/** @name RC522 MODE(0x11) register
 *  @{
 */
#define RC522_MODE_CRC_PRESET_MASK	0x03	///< Preset of the CRC_A unit
#define RC522_MODE_CRC_PRESET_6363	0x01	///< Preset 0x6363, what ISO/IEC 14443-3 Type A wants
#define RC522_MODE_POL_MFIN_MASK	0x08	///< Polarity of MFIN
#define RC522_MODE_TX_WAIT_RF_MASK	0x20	///< Waits for the RF field before sending
#define RC522_MODE_MSB_FIRST_MASK	0x80	///< CRC over the data with the MSB first
/** @} */

/** @name RC522 TX_CONTROL(0x14) register
 *  @{
 */
#define RC522_TC_TX1_RF_EN_MASK			0x01	///< Driver TX1 carries the carrier
#define RC522_TC_TX2_RF_EN_MASK			0x02	///< Driver TX2 carries the carrier
#define RC522_TC_ANTENNA_MASK			0x03	///< Both drivers, which is what turns the antenna on
#define RC522_TC_INV_TX1_RF_OFF_MASK	0x10	///< Inverts TX1 while the driver is off
#define RC522_TC_INV_TX2_RF_OFF_MASK	0x20	///< Inverts TX2 while the driver is off
#define RC522_TC_INV_TX1_RF_ON_MASK		0x40	///< Inverts TX1 while the driver is on
#define RC522_TC_INV_TX2_RF_ON_MASK		0x80	///< Inverts TX2 while the driver is on
/** @} */

/** @name RC522 TX_ASK(0x15) register
 *  @{
 */
#define RC522_TA_FORCE_100_ASK_MASK	0x40	///< 100% ASK, what ISO/IEC 14443-3 Type A wants
/** @} */

/** @name RC522 T_MODE(0x2A) register
 *  @{
 */
#define RC522_TM_PRESCALER_HI_MASK	0x0F	///< High 4 bits of the 12 bit prescaler
#define RC522_TM_AUTO_RESTART_MASK	0x10	///< The timer starts again when it runs down
#define RC522_TM_GATED_MASK			0x60	///< Signal that gates the timer
#define RC522_TM_AUTO_MASK			0x80	///< The timer runs for every frame sent
/** @} */

/** @name RC522 AUTO_TEST(0x36) register
 *  @{
 */
#define RC522_AT_SELF_TEST_MASK		0x0F	///< 9 runs the self test, 0 turns it off
#define RC522_AT_SELF_TEST_ENABLE	0x09	///< Value of the field that runs the self test
/** @} */


/**
 * @brief Gain of the receiver, bits 6-4 of RC522_REG_RF_CFG.
 */
typedef enum EnPifRc522RxGain
{
	RC522_RX_GAIN_18DB		= 0 << 4,	///< 18 dB
	RC522_RX_GAIN_23DB		= 1 << 4,	///< 23 dB
	RC522_RX_GAIN_18DB_2	= 2 << 4,	///< 18 dB, the same as RC522_RX_GAIN_18DB
	RC522_RX_GAIN_23DB_2	= 3 << 4,	///< 23 dB, the same as RC522_RX_GAIN_23DB
	RC522_RX_GAIN_33DB		= 4 << 4,	///< 33 dB, what the chip starts with
	RC522_RX_GAIN_38DB		= 5 << 4,	///< 38 dB
	RC522_RX_GAIN_43DB		= 6 << 4,	///< 43 dB
	RC522_RX_GAIN_48DB		= 7 << 4,	///< 48 dB

	RC522_RX_GAIN_MASK		= 0x70		///< Mask of the field
} PifRc522RxGain;


/**
 * @brief Commands sent to the card, from ISO/IEC 14443-3 and the MIFARE data sheets.
 */
typedef enum EnPifRc522PiccCommand
{
	RC522_PICC_CMD_REQA				= 0x26,	///< Asks the cards in the idle state to answer, 7 bits
	RC522_PICC_CMD_WUPA				= 0x52,	///< Asks the idle and the halted cards to answer, 7 bits
	RC522_PICC_CMD_CT				= 0x88,	///< Cascade tag, the first byte of a UID that goes on
	RC522_PICC_CMD_SEL_CL1			= 0x93,	///< Anticollision and select, cascade level 1
	RC522_PICC_CMD_SEL_CL2			= 0x95,	///< Anticollision and select, cascade level 2
	RC522_PICC_CMD_SEL_CL3			= 0x97,	///< Anticollision and select, cascade level 3
	RC522_PICC_CMD_HLTA				= 0x50,	///< Puts the card that is selected into the halted state
	RC522_PICC_CMD_RATS				= 0xE0,	///< Asks an ISO/IEC 14443-4 card for its answer to select

	RC522_PICC_CMD_MF_AUTH_KEY_A	= 0x60,	///< MIFARE Classic: authenticate a sector with key A
	RC522_PICC_CMD_MF_AUTH_KEY_B	= 0x61,	///< MIFARE Classic: authenticate a sector with key B
	RC522_PICC_CMD_MF_READ			= 0x30,	///< Reads a block of 16 bytes, 4 pages on an Ultralight
	RC522_PICC_CMD_MF_WRITE			= 0xA0,	///< Writes a block of 16 bytes
	RC522_PICC_CMD_MF_DECREMENT		= 0xC0,	///< Takes from a value block, into the internal register
	RC522_PICC_CMD_MF_INCREMENT		= 0xC1,	///< Adds to a value block, into the internal register
	RC522_PICC_CMD_MF_RESTORE		= 0xC2,	///< Reads a value block into the internal register
	RC522_PICC_CMD_MF_TRANSFER		= 0xB0,	///< Writes the internal register to a value block

	RC522_PICC_CMD_UL_WRITE			= 0xA2	///< MIFARE Ultralight: writes a page of 4 bytes
} PifRc522PiccCommand;

#define RC522_PICC_MF_ACK		0x0A	///< The 4 bit answer of a MIFARE card that took a command


/**
 * @brief Kind of card, worked out from the SAK by pifRc522_GetPiccType().
 */
typedef enum EnPifRc522PiccType
{
	RC522_PICC_TYPE_UNKNOWN,		///< The SAK matches none of the ones below
	RC522_PICC_TYPE_ISO_14443_4,	///< Follows ISO/IEC 14443-4
	RC522_PICC_TYPE_ISO_18092,		///< Follows ISO/IEC 18092 (NFC)
	RC522_PICC_TYPE_MIFARE_MINI,	///< MIFARE Classic Mini, 320 bytes
	RC522_PICC_TYPE_MIFARE_1K,		///< MIFARE Classic 1K
	RC522_PICC_TYPE_MIFARE_4K,		///< MIFARE Classic 4K
	RC522_PICC_TYPE_MIFARE_UL,		///< MIFARE Ultralight or Ultralight C
	RC522_PICC_TYPE_MIFARE_PLUS,	///< MIFARE Plus
	RC522_PICC_TYPE_MIFARE_DESFIRE,	///< MIFARE DESFire
	RC522_PICC_TYPE_TNP3XXX,		///< Infineon SLE 66R35, as used by the TNP3xxx toys
	RC522_PICC_TYPE_NOT_COMPLETE	///< The SAK says the UID is not complete yet
} PifRc522PiccType;


/**
 * @brief How the last exchange with a card went. It is kept in _status, and every function that makes
 *        one also sets pif_error from it.
 */
typedef enum EnPifRc522Status
{
	RC522_STATUS_OK,			///< Went through
	RC522_STATUS_ERROR,			///< The chip reported an error, or the answer was malformed. pif_error: E_WRONG_DATA
	RC522_STATUS_COLLISION,		///< More than one card answered. pif_error: E_WRONG_DATA
	RC522_STATUS_TIMEOUT,		///< No card answered in time. pif_error: E_TIMEOUT
	RC522_STATUS_NO_ROOM,		///< The buffer of the caller is too small for the answer. pif_error: E_OVERFLOW_BUFFER
	RC522_STATUS_CRC_WRONG,		///< The CRC_A of the answer did not match. pif_error: E_MISMATCH_CRC
	RC522_STATUS_MIFARE_NACK,	///< The card turned the command down. pif_error: E_RECEIVE_NACK
	RC522_STATUS_BUS_ERROR,		///< The bus to the chip failed. pif_error: as the bus set it
	RC522_STATUS_INTERNAL_ERROR	///< The anticollision loop went wrong. pif_error: E_INVALID_STATE
} PifRc522Status;


/**
 * @class StPifRc522Uid
 * @brief UID of a card and the SAK that came with its last cascade level.
 */
typedef struct StPifRc522Uid
{
	uint8_t size;							///< Bytes of the UID: 4, 7 or 10. 0 when none is known.
	uint8_t uid[PIF_RC522_MAX_UID_SIZE];	///< The UID, first byte first
	uint8_t sak;							///< Select acknowledge of the last cascade level
} PifRc522Uid;

/**
 * @class StPifRc522Key
 * @brief Key A or key B of a MIFARE Classic sector.
 */
typedef struct StPifRc522Key
{
	uint8_t key[PIF_RC522_KEY_SIZE];	///< The 6 bytes of the key
} PifRc522Key;


struct StPifRc522;
typedef struct StPifRc522 PifRc522;

/**
 * @class StPifRc522Ops
 * @brief Register access the bus module gives. Both are required.
 * @details The two buses of the chip do not address it the same way, so each bus module gives its own
 *          pair instead of the driver reading the registers through PifDeviceReg itself. size is at most
 *          PIF_RC522_FIFO_SIZE.
 */
typedef struct StPifRc522Ops
{
	BOOL (*read)(PifRc522 *p_owner, uint8_t reg, uint8_t *p_data, uint8_t size);	///< Reads size bytes from one register. The FIFO gives size bytes of data, another register the same byte size times.
	BOOL (*write)(PifRc522 *p_owner, uint8_t reg, uint8_t *p_data, uint8_t size);	///< Writes size bytes to one register.
} PifRc522Ops;

/**
 * @brief Drives the NRSTPD pin of the chip, where the board has one on a port pin.
 */
typedef void (*PifActRc522Reset)(SWITCH state);

/**
 * @brief Gets the card the detect task found and selected. p_uid points into the instance and is good
 *        until the task runs again.
 */
typedef void (*PifEvtRc522Detect)(PifRc522 *p_owner, PifRc522Uid *p_uid);

/**
 * @brief Says that the card the task reported is gone.
 */
typedef void (*PifEvtRc522Remove)(PifRc522 *p_owner);


/**
 * @class StPifRc522
 * @brief MFRC522 reader.
 */
struct StPifRc522
{
	// Public Member Variable
	/// Optional. Drives NRSTPD, which pifRc522_Reset() pulses before it falls back on the soft reset.
	/// The bus module clears the instance before it sets the chip up, so the reset of the setup is
	/// always the soft one; set this afterwards, for the resets the application asks for.
	PifActRc522Reset act_reset;
	PifEvtRc522Detect evt_detect;	///< Gets each card the detect task selects. May be NULL.
	PifEvtRc522Remove evt_remove;	///< Gets the card leaving the field. May be NULL.
	/// Polls of the detect task in a row that have to find nothing before the card counts as gone. 2 by
	/// default: a single poll fails often enough on a card lying still in the field.
	uint8_t detect_miss_count;

	// Read-only Member Variable
	PifId _id;					///< Instance ID
	PifDeviceReg *_p_device;	///< SPI or I2C device of the chip
	PifRc522Status _status;		///< How the last exchange with a card went
	uint8_t _error_reg;			///< RC522_REG_ERROR after the last exchange
	uint8_t _coll_pos;			///< Bit of the collision the anticollision loop saw last, 0 for none
	PifRc522Uid _uid;			///< Card selected last. _uid.size is 0 until one is.
	PifTask *_p_task;			///< Detect task, paused until pifRc522_StartDetect()

	// Private Member Variable
	const PifRc522Ops *__p_ops;
	BOOL __card_present;
	uint8_t __miss_count;
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Resets the chip and sets it up for ISO/IEC 14443-3 Type A: the timer on automatic with a 25 ms
 *        run, 100% ASK, the CRC_A preset of 0x6363, and the antenna on. It also adds the detect task,
 *        paused. The bus module calls it once _p_device and the register access are in place, so a
 *        client uses pifRc522Spi_Init() or pifRc522I2c_Init() instead. It holds the CPU for some tens of ms.
 * @param p_owner Pointer to the owner instance.
 * @param id Instance ID, or PIF_ID_AUTO.
 * @param name Name of the detect task. If NULL, "RC522" is used.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522_Config(PifRc522 *p_owner, PifId id, const char *name);

/**
 * @brief Removes the detect task. The bus module calls it from its own Clear.
 * @param p_owner Pointer to the owner instance.
 */
void pifRc522_Clear(PifRc522 *p_owner);

/**
 * @brief Resets the chip: a pulse on NRSTPD when act_reset is set, otherwise the soft reset command,
 *        then the wait for the power down bit to clear and the setup of pifRc522_Config() again, since
 *        a reset leaves the registers at defaults that no Type A card answers.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE on success, FALSE with pif_error set to E_TIMEOUT when the chip does not come back.
 */
BOOL pifRc522_Reset(PifRc522 *p_owner);

/**
 * @brief Reads one register.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register to read.
 * @param p_data Receives the value.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522_ReadReg(PifRc522 *p_owner, PifRc522Reg reg, uint8_t *p_data);

/**
 * @brief Reads one register size times. On RC522_REG_FIFO_DATA that empties size bytes out of the FIFO.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register to read.
 * @param p_data Buffer that receives the bytes.
 * @param size Bytes to read, at most PIF_RC522_FIFO_SIZE.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522_ReadRegs(PifRc522 *p_owner, PifRc522Reg reg, uint8_t *p_data, uint8_t size);

/**
 * @brief Writes one register.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register to write.
 * @param data Value.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522_WriteReg(PifRc522 *p_owner, PifRc522Reg reg, uint8_t data);

/**
 * @brief Writes size bytes to one register. On RC522_REG_FIFO_DATA that fills the FIFO.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register to write.
 * @param p_data Bytes to write.
 * @param size Bytes to write, at most PIF_RC522_FIFO_SIZE.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522_WriteRegs(PifRc522 *p_owner, PifRc522Reg reg, uint8_t *p_data, uint8_t size);

/**
 * @brief Sets the bits of a register that are up in mask and leaves the rest.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register to change.
 * @param mask Bits to set.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522_SetRegBits(PifRc522 *p_owner, PifRc522Reg reg, uint8_t mask);

/**
 * @brief Clears the bits of a register that are up in mask and leaves the rest.
 * @param p_owner Pointer to the owner instance.
 * @param reg Register to change.
 * @param mask Bits to clear.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522_ClearRegBits(PifRc522 *p_owner, PifRc522Reg reg, uint8_t mask);

/**
 * @brief Turns the antenna drivers on. A card needs about 5 ms of field before it answers.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522_AntennaOn(PifRc522 *p_owner);

/**
 * @brief Turns the antenna drivers off, which also drops every card in the field back to idle.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522_AntennaOff(PifRc522 *p_owner);

/**
 * @brief Sets the gain of the receiver.
 * @param p_owner Pointer to the owner instance.
 * @param gain Gain to set.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522_SetAntennaGain(PifRc522 *p_owner, PifRc522RxGain gain);

/**
 * @brief Reads the gain of the receiver.
 * @param p_owner Pointer to the owner instance.
 * @param p_gain Receives the gain.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522_GetAntennaGain(PifRc522 *p_owner, PifRc522RxGain *p_gain);

/**
 * @brief Reads the version register. 0x91 is an MFRC522 version 1.0 and 0x92 a version 2.0; the clones
 *        on cheap boards answer with other values.
 * @param p_owner Pointer to the owner instance.
 * @param p_version Receives the value.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522_GetVersion(PifRc522 *p_owner, uint8_t *p_version);

/**
 * @brief Runs the self test of the chip and gives back the 64 bytes it leaves in the FIFO. What those
 *        bytes should be depends on the firmware version, so the caller compares them with the table in
 *        the datasheet for the version pifRc522_GetVersion() reports. The chip is left reset and set up
 *        again, as pifRc522_Config() leaves it.
 * @param p_owner Pointer to the owner instance.
 * @param p_result Buffer of PIF_RC522_FIFO_SIZE bytes that receives the digest.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522_SelfTest(PifRc522 *p_owner, uint8_t *p_result);

/**
 * @brief Runs the CRC_A unit of the chip over a buffer.
 * @param p_owner Pointer to the owner instance.
 * @param p_data Bytes to run over.
 * @param size Bytes to run over, at most PIF_RC522_FIFO_SIZE.
 * @param p_result Receives the 2 bytes of the CRC_A, low byte first, as a frame carries them.
 * @return TRUE on success, FALSE with pif_error set to E_TIMEOUT when the unit does not answer.
 */
BOOL pifRc522_CalculateCrc(PifRc522 *p_owner, uint8_t *p_data, uint8_t size, uint8_t *p_result);

/**
 * @brief Runs a command of the chip that talks to a card and waits for it to end.
 * @param p_owner Pointer to the owner instance.
 * @param command RC522_CMD_TRANSCEIVE or RC522_CMD_MF_AUTHENT.
 * @param wait_irq Bits of RC522_REG_COM_IRQ that say the command is over.
 * @param p_send Bytes to send.
 * @param send_size Bytes to send.
 * @param p_back Buffer for the answer, or NULL to keep none.
 * @param p_back_size In: room in p_back. Out: bytes of the answer. NULL with p_back NULL.
 * @param p_valid_bits In: bits of the last byte to send, 0 for all 8. Out: valid bits of the last byte
 *        received, 0 for all 8. May be NULL for 8 in and the count dropped.
 * @param rx_align Bit of p_back[0] the first bit received is put at. The bits below it are left alone.
 * @param check_crc TRUE to take the last 2 bytes of the answer as its CRC_A and check them.
 * @return TRUE when _status is RC522_STATUS_OK, otherwise FALSE with _status and pif_error set.
 */
BOOL pifRc522_CommunicateWithPicc(PifRc522 *p_owner, PifRc522Command command, uint8_t wait_irq, uint8_t *p_send,
		uint8_t send_size, uint8_t *p_back, uint8_t *p_back_size, uint8_t *p_valid_bits, uint8_t rx_align,
		BOOL check_crc);

/**
 * @brief Sends a frame to the card and takes its answer, which is pifRc522_CommunicateWithPicc() with
 *        RC522_CMD_TRANSCEIVE and the receive and idle requests.
 * @param p_owner Pointer to the owner instance.
 * @param p_send Bytes to send.
 * @param send_size Bytes to send.
 * @param p_back Buffer for the answer, or NULL to keep none.
 * @param p_back_size In: room in p_back. Out: bytes of the answer. NULL with p_back NULL.
 * @param p_valid_bits As pifRc522_CommunicateWithPicc() takes it.
 * @param rx_align As pifRc522_CommunicateWithPicc() takes it.
 * @param check_crc As pifRc522_CommunicateWithPicc() takes it.
 * @return TRUE on success, FALSE with _status and pif_error set.
 */
BOOL pifRc522_TransceiveData(PifRc522 *p_owner, uint8_t *p_send, uint8_t send_size, uint8_t *p_back,
		uint8_t *p_back_size, uint8_t *p_valid_bits, uint8_t rx_align, BOOL check_crc);

/**
 * @brief Sends REQA and takes the ATQA of a card in the idle state. A halted card says nothing to it.
 * @param p_owner Pointer to the owner instance.
 * @param p_atqa Buffer of at least 2 bytes that receives the ATQA.
 * @param p_size In: room in p_atqa. Out: bytes of the ATQA, which is 2.
 * @return TRUE when a card answered, FALSE with _status set, RC522_STATUS_TIMEOUT when none did.
 */
BOOL pifRc522_PiccRequestA(PifRc522 *p_owner, uint8_t *p_atqa, uint8_t *p_size);

/**
 * @brief Sends WUPA, which the halted cards answer as well as the idle ones.
 * @param p_owner Pointer to the owner instance.
 * @param p_atqa Buffer of at least 2 bytes that receives the ATQA.
 * @param p_size In: room in p_atqa. Out: bytes of the ATQA, which is 2.
 * @return TRUE when a card answered, FALSE with _status set.
 */
BOOL pifRc522_PiccWakeupA(PifRc522 *p_owner, uint8_t *p_atqa, uint8_t *p_size);

/**
 * @brief Runs the anticollision loop and selects one card, filling in its UID and SAK. With valid_bits
 *        above 0 the first bits of p_uid are taken as known, which picks one card out of several.
 * @param p_owner Pointer to the owner instance.
 * @param p_uid In: the known part of the UID when valid_bits is not 0. Out: the whole UID, its size and
 *        the SAK.
 * @param valid_bits Bits of p_uid that are known, 0 for none and at most 80.
 * @return TRUE on success, FALSE with _status set, RC522_STATUS_COLLISION when the loop could not pick
 *         one card out.
 */
BOOL pifRc522_PiccSelect(PifRc522 *p_owner, PifRc522Uid *p_uid, uint8_t valid_bits);

/**
 * @brief Sends HLTA, which puts the card that is selected into the halted state. Only WUPA brings it
 *        back from there, so a reader that polls with REQA stops seeing it until it leaves the field.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE on success, FALSE with _status set.
 */
BOOL pifRc522_PiccHaltA(PifRc522 *p_owner);

/**
 * @brief Tells whether a card in the idle state is in the field, with REQA.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE when one answered, otherwise FALSE.
 */
BOOL pifRc522_IsNewCardPresent(PifRc522 *p_owner);

/**
 * @brief Selects a card and leaves its UID in _uid. Call it after pifRc522_IsNewCardPresent().
 * @param p_owner Pointer to the owner instance.
 * @return TRUE on success, FALSE with _status set.
 */
BOOL pifRc522_ReadCardSerial(PifRc522 *p_owner);

/**
 * @brief Works out the kind of card from a SAK.
 * @param sak SAK of the card, as pifRc522_PiccSelect() left it in the UID.
 * @return The kind of card.
 */
PifRc522PiccType pifRc522_GetPiccType(uint8_t sak);

/**
 * @brief Gives the name of a kind of card, for a log line.
 * @param type Kind of card.
 * @return Pointer to a constant string. Never NULL.
 */
const char* pifRc522_GetPiccTypeName(PifRc522PiccType type);

/**
 * @brief Authenticates a MIFARE Classic sector, which the card needs before any block of it is read or
 *        written. The cipher stays on until pifRc522_StopCrypto1(), and no other card can be talked to
 *        while it does.
 * @param p_owner Pointer to the owner instance.
 * @param command RC522_PICC_CMD_MF_AUTH_KEY_A or RC522_PICC_CMD_MF_AUTH_KEY_B.
 * @param block_addr A block of the sector to open, which is usually its first.
 * @param p_key The 6 byte key.
 * @param p_uid UID of the card, whose last 4 bytes go into the authentication.
 * @return TRUE on success, FALSE with _status set, RC522_STATUS_TIMEOUT when the key is wrong, since a
 *         card that does not take the key says nothing.
 */
BOOL pifRc522_MifareAuthenticate(PifRc522 *p_owner, PifRc522PiccCommand command, uint8_t block_addr,
		PifRc522Key *p_key, PifRc522Uid *p_uid);

/**
 * @brief Turns the MIFARE Classic cipher off. Call it after the blocks of a card are done with, before
 *        another card is selected.
 * @param p_owner Pointer to the owner instance.
 */
void pifRc522_StopCrypto1(PifRc522 *p_owner);

/**
 * @brief Reads a block of 16 bytes, which on an Ultralight is 4 pages from the one named. The sector
 *        has to be authenticated first on a Classic.
 * @param p_owner Pointer to the owner instance.
 * @param block_addr Block, or page on an Ultralight.
 * @param p_buffer Buffer of at least PIF_RC522_READ_SIZE bytes: the block and the 2 CRC_A bytes.
 * @param p_size In: room in p_buffer. Out: bytes read, which is PIF_RC522_READ_SIZE.
 * @return TRUE on success, FALSE with _status set.
 */
BOOL pifRc522_MifareRead(PifRc522 *p_owner, uint8_t block_addr, uint8_t *p_buffer, uint8_t *p_size);

/**
 * @brief Writes a block of 16 bytes of a MIFARE Classic. The sector has to be authenticated first.
 * @param p_owner Pointer to the owner instance.
 * @param block_addr Block to write. Block 0 of a card cannot be written, nor can a sector trailer be
 *        written with a key that is not allowed to.
 * @param p_data The bytes to write.
 * @param size Bytes to write, which has to be PIF_RC522_BLOCK_SIZE.
 * @return TRUE on success, FALSE with _status set.
 */
BOOL pifRc522_MifareWrite(PifRc522 *p_owner, uint8_t block_addr, uint8_t *p_data, uint8_t size);

/**
 * @brief Writes a page of 4 bytes of a MIFARE Ultralight.
 * @param p_owner Pointer to the owner instance.
 * @param page Page to write, from 2 on. Pages 0 and 1 hold the UID.
 * @param p_data The bytes to write.
 * @param size Bytes to write, which has to be 4.
 * @return TRUE on success, FALSE with _status set.
 */
BOOL pifRc522_MifareUltralightWrite(PifRc522 *p_owner, uint8_t page, uint8_t *p_data, uint8_t size);

/**
 * @brief Takes delta from a value block into the internal register of the card. pifRc522_MifareTransfer()
 *        then writes the register to a block.
 * @param p_owner Pointer to the owner instance.
 * @param block_addr Value block.
 * @param delta Amount to take, which is not negative.
 * @return TRUE on success, FALSE with _status set.
 */
BOOL pifRc522_MifareDecrement(PifRc522 *p_owner, uint8_t block_addr, int32_t delta);

/**
 * @brief Adds delta to a value block into the internal register of the card, as
 *        pifRc522_MifareDecrement() takes from it.
 * @param p_owner Pointer to the owner instance.
 * @param block_addr Value block.
 * @param delta Amount to add, which is not negative.
 * @return TRUE on success, FALSE with _status set.
 */
BOOL pifRc522_MifareIncrement(PifRc522 *p_owner, uint8_t block_addr, int32_t delta);

/**
 * @brief Reads a value block into the internal register of the card without changing it.
 * @param p_owner Pointer to the owner instance.
 * @param block_addr Value block.
 * @return TRUE on success, FALSE with _status set.
 */
BOOL pifRc522_MifareRestore(PifRc522 *p_owner, uint8_t block_addr);

/**
 * @brief Writes the internal register of the card to a value block.
 * @param p_owner Pointer to the owner instance.
 * @param block_addr Value block.
 * @return TRUE on success, FALSE with _status set.
 */
BOOL pifRc522_MifareTransfer(PifRc522 *p_owner, uint8_t block_addr);

/**
 * @brief Reads a value block and gives the value in it.
 * @param p_owner Pointer to the owner instance.
 * @param block_addr Value block.
 * @param p_value Receives the value.
 * @return TRUE on success, FALSE with _status set, RC522_STATUS_ERROR when the block is not a value block.
 */
BOOL pifRc522_MifareGetValue(PifRc522 *p_owner, uint8_t block_addr, int32_t *p_value);

/**
 * @brief Writes a value block: the value, its complement, the value again and the address bytes.
 * @param p_owner Pointer to the owner instance.
 * @param block_addr Value block.
 * @param value Value to put in it.
 * @return TRUE on success, FALSE with _status set.
 */
BOOL pifRc522_MifareSetValue(PifRc522 *p_owner, uint8_t block_addr, int32_t value);

/**
 * @brief Polls for a card every period and reports it with evt_detect. The poll wakes the halted cards
 *        too, so a card left in the field is reported once and then kept, and evt_remove comes when it
 *        has been missed detect_miss_count times running. One poll takes a few ms, and up to about
 *        PIF_RC522_COMM_TIMEOUT_MS when no card is there, so give it a period well above that.
 * @param p_owner Pointer to the owner instance.
 * @param period1ms Poll period in units of 1 ms.
 * @return TRUE on success, FALSE on failure.
 */
BOOL pifRc522_StartDetect(PifRc522 *p_owner, uint16_t period1ms);

/**
 * @brief Stops the polling. A card that was there is forgotten without evt_remove.
 * @param p_owner Pointer to the owner instance.
 */
void pifRc522_StopDetect(PifRc522 *p_owner);

#ifdef __cplusplus
}
#endif


#endif  // PIF_RC522_H
