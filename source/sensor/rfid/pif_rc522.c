// SPDX-License-Identifier: BSD-3-Clause
#include "sensor/rfid/pif_rc522.h"


// Timer of the chip: the prescaler divides the 13.56MHz carrier by 2 * 169 + 1 = 339, which gives
// 40kHz, so one tick is 25us and the reload of 1000 ticks makes 25ms. RC522_TM_AUTO_MASK starts it at
// the end of every frame sent, so a card that says nothing ends the transceive by itself.
#define RC522_TIMER_PRESCALER		169
#define RC522_TIMER_RELOAD			1000

// How long the chip is given to come out of a reset, in ms. The datasheet gives the oscillator start-up
// time as 37.74us, but a board whose crystal is slow to run up takes longer.
#define RC522_RESET_TIMEOUT_MS		50

// How long NRSTPD is held low, in ms. The datasheet asks for at least 100ns.
#define RC522_HARD_RESET_LOW_MS		1

// Requests that say a transceive is over: a frame came in, or the command ended on its own.
#define RC522_WAIT_IRQ_TRANSCEIVE	(RC522_COM_IRQ_RX_MASK | RC522_COM_IRQ_IDLE_MASK)
// An authentication sends and receives inside the chip, so only the idle request comes.
#define RC522_WAIT_IRQ_AUTHENT		RC522_COM_IRQ_IDLE_MASK


/**
 * @fn _setStatus
 * @brief Keeps how an exchange went and sets pif_error to match.
 * @param p_owner Pointer to the owner instance.
 * @param status How it went.
 * @return TRUE for RC522_STATUS_OK, otherwise FALSE.
 */
static BOOL _setStatus(PifRc522 *p_owner, PifRc522Status status)
{
	p_owner->_status = status;
	switch (status) {
	case RC522_STATUS_OK:
		return TRUE;

	case RC522_STATUS_TIMEOUT:
		pif_error = E_TIMEOUT;
		break;

	case RC522_STATUS_NO_ROOM:
		pif_error = E_OVERFLOW_BUFFER;
		break;

	case RC522_STATUS_CRC_WRONG:
		pif_error = E_MISMATCH_CRC;
		break;

	case RC522_STATUS_MIFARE_NACK:
		pif_error = E_RECEIVE_NACK;
		break;

	case RC522_STATUS_INTERNAL_ERROR:
		pif_error = E_INVALID_STATE;
		break;

	case RC522_STATUS_BUS_ERROR:
		// The bus left its own error in pif_error.
		break;

	default:
		pif_error = E_WRONG_DATA;
		break;
	}
	return FALSE;
}

/**
 * @fn _setup
 * @brief Puts the registers where ISO/IEC 14443-3 Type A wants them. A reset leaves the chip at its
 *        defaults, so this runs after every one.
 * @param p_owner Pointer to the owner instance.
 * @return TRUE on success, FALSE on failure.
 */
static BOOL _setup(PifRc522 *p_owner)
{
	if (!pifRc522_WriteReg(p_owner, RC522_REG_T_MODE, RC522_TM_AUTO_MASK |
			((RC522_TIMER_PRESCALER >> 8) & RC522_TM_PRESCALER_HI_MASK))) return FALSE;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_T_PRESCALER, RC522_TIMER_PRESCALER & 0xFF)) return FALSE;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_T_RELOAD_H, RC522_TIMER_RELOAD >> 8)) return FALSE;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_T_RELOAD_L, RC522_TIMER_RELOAD & 0xFF)) return FALSE;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_TX_ASK, RC522_TA_FORCE_100_ASK_MASK)) return FALSE;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_MODE, RC522_MODE_TX_WAIT_RF_MASK | RC522_MODE_POL_MFIN_MASK |
			RC522_MODE_CRC_PRESET_6363)) return FALSE;
	return pifRc522_AntennaOn(p_owner);
}

/**
 * @fn _reqaOrWupa
 * @brief Sends REQA or WUPA, a short frame of 7 bits, and takes the ATQA.
 * @param p_owner Pointer to the owner instance.
 * @param command RC522_PICC_CMD_REQA or RC522_PICC_CMD_WUPA.
 * @param p_atqa Buffer that receives the ATQA.
 * @param p_size In: room in p_atqa. Out: bytes of the ATQA.
 * @return TRUE on success, FALSE with _status set.
 */
static BOOL _reqaOrWupa(PifRc522 *p_owner, uint8_t command, uint8_t *p_atqa, uint8_t *p_size)
{
	uint8_t valid_bits, cmd = command;

	if (!p_atqa || !p_size) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (*p_size < 2) return _setStatus(p_owner, RC522_STATUS_NO_ROOM);

	// REQA and WUPA always go at 106 kBd, so the chip goes back to it and to the modulation width
	// that belongs with it, in case the card talked to last moved it to another rate.
	if (!pifRc522_WriteReg(p_owner, RC522_REG_TX_MODE, 0x00) ||
			!pifRc522_WriteReg(p_owner, RC522_REG_RX_MODE, 0x00) ||
			!pifRc522_WriteReg(p_owner, RC522_REG_MOD_WIDTH, 0x26)) {
		return _setStatus(p_owner, RC522_STATUS_BUS_ERROR);
	}

	// The bits a collision wiped out stay cleared, which is what the anticollision loop counts on.
	if (!pifRc522_ClearRegBits(p_owner, RC522_REG_COLL, RC522_COLL_VALUES_AFTER_MASK)) {
		return _setStatus(p_owner, RC522_STATUS_BUS_ERROR);
	}
	valid_bits = 7;		// REQA and WUPA are short frames of 7 bits
	if (!pifRc522_TransceiveData(p_owner, &cmd, 1, p_atqa, p_size, &valid_bits, 0, FALSE)) return FALSE;
	// An ATQA is 2 whole bytes; anything else is not one.
	if (*p_size != 2 || valid_bits != 0) return _setStatus(p_owner, RC522_STATUS_ERROR);
	return TRUE;
}

/**
 * @fn _mifareTransceive
 * @brief Sends a MIFARE command with its CRC_A and checks the 4 bit acknowledge that comes back.
 * @param p_owner Pointer to the owner instance.
 * @param p_send Bytes of the command, without the CRC_A.
 * @param send_size Bytes of the command, at most PIF_RC522_BLOCK_SIZE.
 * @param accept_timeout TRUE where no answer is the right answer, as after the data of an increment.
 * @return TRUE on success, FALSE with _status set.
 */
static BOOL _mifareTransceive(PifRc522 *p_owner, uint8_t *p_send, uint8_t send_size, BOOL accept_timeout)
{
	uint8_t buffer[PIF_RC522_BLOCK_SIZE + 2];
	uint8_t size, valid_bits = 0;

	if (!p_send || send_size > PIF_RC522_BLOCK_SIZE) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memcpy(buffer, p_send, send_size);
	if (!pifRc522_CalculateCrc(p_owner, buffer, send_size, &buffer[send_size])) {
		return _setStatus(p_owner, RC522_STATUS_BUS_ERROR);
	}
	size = sizeof(buffer);
	if (!pifRc522_CommunicateWithPicc(p_owner, RC522_CMD_TRANSCEIVE, RC522_WAIT_IRQ_TRANSCEIVE, buffer,
			send_size + 2, buffer, &size, &valid_bits, 0, FALSE)) {
		// The card answers the second half of a write with nothing at all.
		if (accept_timeout && p_owner->_status == RC522_STATUS_TIMEOUT) return _setStatus(p_owner, RC522_STATUS_OK);
		return FALSE;
	}
	// The answer is the 4 bit ACK or NAK and nothing else.
	if (size != 1 || valid_bits != 4) return _setStatus(p_owner, RC522_STATUS_ERROR);
	if (buffer[0] != RC522_PICC_MF_ACK) return _setStatus(p_owner, RC522_STATUS_MIFARE_NACK);
	return TRUE;
}

/**
 * @fn _mifareTwoStep
 * @brief Runs a command that takes its 4 byte operand in a frame of its own: increment, decrement and
 *        restore.
 * @param p_owner Pointer to the owner instance.
 * @param command Command of the card.
 * @param block_addr Value block.
 * @param data Operand, sent low byte first. Ignored by restore, which still wants it sent.
 * @return TRUE on success, FALSE with _status set.
 */
static BOOL _mifareTwoStep(PifRc522 *p_owner, uint8_t command, uint8_t block_addr, int32_t data)
{
	uint8_t buffer[4];

	buffer[0] = command;
	buffer[1] = block_addr;
	if (!_mifareTransceive(p_owner, buffer, 2, FALSE)) return FALSE;

	buffer[0] = (uint8_t)(data & 0xFF);
	buffer[1] = (uint8_t)((data >> 8) & 0xFF);
	buffer[2] = (uint8_t)((data >> 16) & 0xFF);
	buffer[3] = (uint8_t)((data >> 24) & 0xFF);
	// The card says nothing when it takes the operand.
	return _mifareTransceive(p_owner, buffer, 4, TRUE);
}

/**
 * @fn _doTask
 * @brief Polls for a card and reports what changed with evt_detect and evt_remove.
 * @param p_task Pointer to the task instance that invokes this callback.
 * @return 0, the task keeping its period.
 */
static uint32_t _doTask(PifTask *p_task)
{
	PifRc522 *p_owner = (PifRc522 *)p_task->_p_context;
	PifRc522Uid uid;
	uint8_t atqa[2], size = sizeof(atqa);

	memset(&uid, 0, sizeof(uid));
	// WUPA rather than REQA: the card that was reported was halted, and only WUPA brings it back, so
	// a card lying still in the field keeps answering instead of looking gone.
	if (!pifRc522_PiccWakeupA(p_owner, atqa, &size) || !pifRc522_PiccSelect(p_owner, &uid, 0)) {
		if (p_owner->__card_present) {
			p_owner->__miss_count++;
			if (p_owner->__miss_count >= p_owner->detect_miss_count) {
				p_owner->__card_present = FALSE;
				p_owner->__miss_count = 0;
				p_owner->_uid.size = 0;
				if (p_owner->evt_remove) (*p_owner->evt_remove)(p_owner);
			}
		}
		return 0;
	}

	p_owner->__miss_count = 0;
	// The same card still lying there is not reported again.
	if (p_owner->__card_present && uid.size == p_owner->_uid.size &&
			!memcmp(uid.uid, p_owner->_uid.uid, uid.size)) {
		pifRc522_PiccHaltA(p_owner);
		return 0;
	}

	p_owner->_uid = uid;
	p_owner->__card_present = TRUE;
	if (p_owner->evt_detect) (*p_owner->evt_detect)(p_owner, &p_owner->_uid);
	// Halted, so that the next poll starts from a known state whether the card stays or not.
	pifRc522_PiccHaltA(p_owner);
	return 0;
}

BOOL pifRc522_Config(PifRc522 *p_owner, PifId id, const char *name)
{
	if (!p_owner || !p_owner->_p_device || !p_owner->__p_ops) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->detect_miss_count = 2;

	if (!pifRc522_Reset(p_owner)) return FALSE;

	p_owner->_p_task = pifTaskManager_Add(PIF_ID_AUTO, TM_PERIOD, 200000, _doTask, p_owner, FALSE);	// 200ms
	if (!p_owner->_p_task) return FALSE;
	p_owner->_p_task->name = name ? name : "RC522";

	if (id == PIF_ID_AUTO) id = pif_id++;
	p_owner->_id = id;
	return TRUE;
}

void pifRc522_Clear(PifRc522 *p_owner)
{
	if (p_owner->_p_task) {
		pifTaskManager_Remove(p_owner->_p_task);
		p_owner->_p_task = NULL;
	}
}

BOOL pifRc522_Reset(PifRc522 *p_owner)
{
	uint32_t start;
	uint8_t command;

	if (p_owner->act_reset) {
		(*p_owner->act_reset)(OFF);
		pif_Delay1ms(RC522_HARD_RESET_LOW_MS);
		(*p_owner->act_reset)(ON);
	}
	else {
		if (!pifRc522_WriteReg(p_owner, RC522_REG_COMMAND, RC522_CMD_SOFT_RESET)) return FALSE;
	}

	// The chip clears the power down bit once it is up again. A soft reset does not answer the bus at
	// all for a moment, so a read that fails is not taken as the end of the wait.
	start = pif_cumulative_timer1ms;
	while (TRUE) {
		if (pifRc522_ReadReg(p_owner, RC522_REG_COMMAND, &command) &&
				!(command & RC522_CMD_POWER_DOWN_MASK)) break;
		if (PIF_CHECK_ELAPSE_TIME_1MS(start, RC522_RESET_TIMEOUT_MS)) {
			pif_error = E_TIMEOUT;
			return FALSE;
		}
	}

	// A reset leaves the chip at its defaults, which are of no use for a Type A card, so the setup
	// goes back in here and every caller gets a chip that is ready.
	return _setup(p_owner);
}

BOOL pifRc522_ReadReg(PifRc522 *p_owner, PifRc522Reg reg, uint8_t *p_data)
{
	return pifRc522_ReadRegs(p_owner, reg, p_data, 1);
}

BOOL pifRc522_ReadRegs(PifRc522 *p_owner, PifRc522Reg reg, uint8_t *p_data, uint8_t size)
{
	if (!p_owner || !p_data || !size || size > PIF_RC522_FIFO_SIZE) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	return (*p_owner->__p_ops->read)(p_owner, (uint8_t)reg, p_data, size);
}

BOOL pifRc522_WriteReg(PifRc522 *p_owner, PifRc522Reg reg, uint8_t data)
{
	return pifRc522_WriteRegs(p_owner, reg, &data, 1);
}

BOOL pifRc522_WriteRegs(PifRc522 *p_owner, PifRc522Reg reg, uint8_t *p_data, uint8_t size)
{
	if (!p_owner || !p_data || !size || size > PIF_RC522_FIFO_SIZE) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	return (*p_owner->__p_ops->write)(p_owner, (uint8_t)reg, p_data, size);
}

BOOL pifRc522_SetRegBits(PifRc522 *p_owner, PifRc522Reg reg, uint8_t mask)
{
	uint8_t value;

	if (!pifRc522_ReadReg(p_owner, reg, &value)) return FALSE;
	if ((value & mask) == mask) return TRUE;
	return pifRc522_WriteReg(p_owner, reg, value | mask);
}

BOOL pifRc522_ClearRegBits(PifRc522 *p_owner, PifRc522Reg reg, uint8_t mask)
{
	uint8_t value;

	if (!pifRc522_ReadReg(p_owner, reg, &value)) return FALSE;
	if (!(value & mask)) return TRUE;
	return pifRc522_WriteReg(p_owner, reg, value & ~mask);
}

BOOL pifRc522_AntennaOn(PifRc522 *p_owner)
{
	return pifRc522_SetRegBits(p_owner, RC522_REG_TX_CONTROL, RC522_TC_ANTENNA_MASK);
}

BOOL pifRc522_AntennaOff(PifRc522 *p_owner)
{
	return pifRc522_ClearRegBits(p_owner, RC522_REG_TX_CONTROL, RC522_TC_ANTENNA_MASK);
}

BOOL pifRc522_SetAntennaGain(PifRc522 *p_owner, PifRc522RxGain gain)
{
	uint8_t value;

	if ((uint8_t)gain & ~RC522_RX_GAIN_MASK) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!pifRc522_ReadReg(p_owner, RC522_REG_RF_CFG, &value)) return FALSE;
	return pifRc522_WriteReg(p_owner, RC522_REG_RF_CFG, (value & ~RC522_RX_GAIN_MASK) | (uint8_t)gain);
}

BOOL pifRc522_GetAntennaGain(PifRc522 *p_owner, PifRc522RxGain *p_gain)
{
	uint8_t value;

	if (!p_gain) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!pifRc522_ReadReg(p_owner, RC522_REG_RF_CFG, &value)) return FALSE;
	*p_gain = (PifRc522RxGain)(value & RC522_RX_GAIN_MASK);
	return TRUE;
}

BOOL pifRc522_GetVersion(PifRc522 *p_owner, uint8_t *p_version)
{
	if (!p_version) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	return pifRc522_ReadReg(p_owner, RC522_REG_VERSION, p_version);
}

BOOL pifRc522_SelfTest(PifRc522 *p_owner, uint8_t *p_result)
{
	uint8_t zeroes[25];
	uint8_t value;
	uint32_t start;
	int i;

	if (!p_result) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// The run the datasheet lays out: reset, 25 bytes of 0 into the internal buffer, the self test on,
	// the CRC unit let loose on an empty FIFO, and 64 bytes of digest at the end.
	if (!pifRc522_Reset(p_owner)) return FALSE;
	memset(zeroes, 0, sizeof(zeroes));
	if (!pifRc522_WriteReg(p_owner, RC522_REG_FIFO_LEVEL, RC522_FL_FLUSH_BUFFER_MASK)) return FALSE;
	if (!pifRc522_WriteRegs(p_owner, RC522_REG_FIFO_DATA, zeroes, sizeof(zeroes))) return FALSE;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_COMMAND, RC522_CMD_MEM)) return FALSE;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_AUTO_TEST, RC522_AT_SELF_TEST_ENABLE)) return FALSE;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_FIFO_DATA, 0x00)) return FALSE;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_COMMAND, RC522_CMD_CALC_CRC)) return FALSE;

	start = pif_cumulative_timer1ms;
	while (TRUE) {
		if (!pifRc522_ReadReg(p_owner, RC522_REG_FIFO_LEVEL, &value)) return FALSE;
		if ((value & RC522_FL_LEVEL_MASK) >= PIF_RC522_FIFO_SIZE) break;
		if (PIF_CHECK_ELAPSE_TIME_1MS(start, PIF_RC522_COMM_TIMEOUT_MS)) {
			pif_error = E_TIMEOUT;
			return FALSE;
		}
	}
	if (!pifRc522_WriteReg(p_owner, RC522_REG_COMMAND, RC522_CMD_IDLE)) return FALSE;

	for (i = 0; i < PIF_RC522_FIFO_SIZE; i++) {
		if (!pifRc522_ReadReg(p_owner, RC522_REG_FIFO_DATA, &p_result[i])) return FALSE;
	}

	// The self test stays on until it is turned off, and the chip is of no use for cards until then.
	if (!pifRc522_WriteReg(p_owner, RC522_REG_AUTO_TEST, 0x00)) return FALSE;
	return pifRc522_Reset(p_owner);
}

BOOL pifRc522_CalculateCrc(PifRc522 *p_owner, uint8_t *p_data, uint8_t size, uint8_t *p_result)
{
	uint32_t start;
	uint8_t value;

	if (!p_data || !p_result || !size || size > PIF_RC522_FIFO_SIZE) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!pifRc522_WriteReg(p_owner, RC522_REG_COMMAND, RC522_CMD_IDLE)) return FALSE;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_DIV_IRQ, RC522_DIV_IRQ_CRC_MASK)) return FALSE;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_FIFO_LEVEL, RC522_FL_FLUSH_BUFFER_MASK)) return FALSE;
	if (!pifRc522_WriteRegs(p_owner, RC522_REG_FIFO_DATA, p_data, size)) return FALSE;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_COMMAND, RC522_CMD_CALC_CRC)) return FALSE;

	start = pif_cumulative_timer1ms;
	while (TRUE) {
		if (!pifRc522_ReadReg(p_owner, RC522_REG_DIV_IRQ, &value)) return FALSE;
		if (value & RC522_DIV_IRQ_CRC_MASK) break;
		if (PIF_CHECK_ELAPSE_TIME_1MS(start, PIF_RC522_CRC_TIMEOUT_MS)) {
			pif_error = E_TIMEOUT;
			return FALSE;
		}
	}
	// The unit runs on over the FIFO until it is stopped.
	if (!pifRc522_WriteReg(p_owner, RC522_REG_COMMAND, RC522_CMD_IDLE)) return FALSE;

	// A frame carries the CRC_A low byte first.
	if (!pifRc522_ReadReg(p_owner, RC522_REG_CRC_RESULT_L, &p_result[0])) return FALSE;
	return pifRc522_ReadReg(p_owner, RC522_REG_CRC_RESULT_H, &p_result[1]);
}

BOOL pifRc522_CommunicateWithPicc(PifRc522 *p_owner, PifRc522Command command, uint8_t wait_irq, uint8_t *p_send,
		uint8_t send_size, uint8_t *p_back, uint8_t *p_back_size, uint8_t *p_valid_bits, uint8_t rx_align,
		BOOL check_crc)
{
	uint8_t tx_last_bits, bit_framing, value, error_reg, received_bits = 0;
	uint8_t crc[2], first;
	uint32_t start;

	if (!p_owner || !p_send || !send_size || send_size > PIF_RC522_FIFO_SIZE || rx_align > 7 ||
			(p_back && !p_back_size)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	p_owner->_error_reg = 0;
	p_owner->_coll_pos = 0;

	tx_last_bits = p_valid_bits ? *p_valid_bits : 0;
	bit_framing = (uint8_t)((rx_align << 4) | tx_last_bits);

	if (!pifRc522_WriteReg(p_owner, RC522_REG_COMMAND, RC522_CMD_IDLE)) goto bus_error;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_COM_IRQ, RC522_COM_IRQ_ALL_MASK)) goto bus_error;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_FIFO_LEVEL, RC522_FL_FLUSH_BUFFER_MASK)) goto bus_error;
	if (!pifRc522_WriteRegs(p_owner, RC522_REG_FIFO_DATA, p_send, send_size)) goto bus_error;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_BIT_FRAMING, bit_framing)) goto bus_error;
	if (!pifRc522_WriteReg(p_owner, RC522_REG_COMMAND, (uint8_t)command)) goto bus_error;
	if (command == RC522_CMD_TRANSCEIVE) {
		if (!pifRc522_SetRegBits(p_owner, RC522_REG_BIT_FRAMING, RC522_BF_START_SEND_MASK)) goto bus_error;
	}

	// The timer of the chip ends a transceive no card answers; the deadline here only catches a chip
	// that has stopped answering altogether.
	start = pif_cumulative_timer1ms;
	while (TRUE) {
		if (!pifRc522_ReadReg(p_owner, RC522_REG_COM_IRQ, &value)) goto bus_error;
		if (value & wait_irq) break;
		if (value & RC522_COM_IRQ_TIMER_MASK) return _setStatus(p_owner, RC522_STATUS_TIMEOUT);
		if (PIF_CHECK_ELAPSE_TIME_1MS(start, PIF_RC522_COMM_TIMEOUT_MS)) {
			return _setStatus(p_owner, RC522_STATUS_TIMEOUT);
		}
	}

	if (!pifRc522_ReadReg(p_owner, RC522_REG_ERROR, &error_reg)) goto bus_error;
	p_owner->_error_reg = error_reg;
	if (error_reg & RC522_ERR_FATAL_MASK) return _setStatus(p_owner, RC522_STATUS_ERROR);

	if (p_back && p_back_size) {
		if (!pifRc522_ReadReg(p_owner, RC522_REG_FIFO_LEVEL, &value)) goto bus_error;
		value &= RC522_FL_LEVEL_MASK;
		if (value > *p_back_size) return _setStatus(p_owner, RC522_STATUS_NO_ROOM);
		*p_back_size = value;
		if (value) {
			// With rx_align the bits below it in the first byte belong to the caller, so they are
			// kept and only the bits above it come from the card.
			first = p_back[0];
			if (!pifRc522_ReadRegs(p_owner, RC522_REG_FIFO_DATA, p_back, value)) goto bus_error;
			if (rx_align) {
				uint8_t mask = (uint8_t)(0xFF << rx_align);

				p_back[0] = (uint8_t)((first & ~mask) | (p_back[0] & mask));
			}
		}
		if (!pifRc522_ReadReg(p_owner, RC522_REG_CONTROL, &value)) goto bus_error;
		received_bits = value & RC522_CTRL_RX_LAST_BITS_MASK;
		if (p_valid_bits) *p_valid_bits = received_bits;
	}

	if (error_reg & RC522_ERR_COLL_MASK) {
		if (pifRc522_ReadReg(p_owner, RC522_REG_COLL, &value)) p_owner->_coll_pos = value;
		return _setStatus(p_owner, RC522_STATUS_COLLISION);
	}

	if (p_back && p_back_size && check_crc) {
		// A 4 bit answer of its own is the NAK of a MIFARE card, not a frame with a CRC_A.
		if (*p_back_size == 1 && received_bits == 4) return _setStatus(p_owner, RC522_STATUS_MIFARE_NACK);
		if (*p_back_size < 2 || received_bits != 0) return _setStatus(p_owner, RC522_STATUS_CRC_WRONG);
		if (!pifRc522_CalculateCrc(p_owner, p_back, (uint8_t)(*p_back_size - 2), crc)) goto bus_error;
		if (p_back[*p_back_size - 2] != crc[0] || p_back[*p_back_size - 1] != crc[1]) {
			return _setStatus(p_owner, RC522_STATUS_CRC_WRONG);
		}
	}
	return _setStatus(p_owner, RC522_STATUS_OK);

bus_error:
	return _setStatus(p_owner, RC522_STATUS_BUS_ERROR);
}

BOOL pifRc522_TransceiveData(PifRc522 *p_owner, uint8_t *p_send, uint8_t send_size, uint8_t *p_back,
		uint8_t *p_back_size, uint8_t *p_valid_bits, uint8_t rx_align, BOOL check_crc)
{
	return pifRc522_CommunicateWithPicc(p_owner, RC522_CMD_TRANSCEIVE, RC522_WAIT_IRQ_TRANSCEIVE, p_send,
			send_size, p_back, p_back_size, p_valid_bits, rx_align, check_crc);
}

BOOL pifRc522_PiccRequestA(PifRc522 *p_owner, uint8_t *p_atqa, uint8_t *p_size)
{
	return _reqaOrWupa(p_owner, RC522_PICC_CMD_REQA, p_atqa, p_size);
}

BOOL pifRc522_PiccWakeupA(PifRc522 *p_owner, uint8_t *p_atqa, uint8_t *p_size)
{
	return _reqaOrWupa(p_owner, RC522_PICC_CMD_WUPA, p_atqa, p_size);
}

BOOL pifRc522_PiccSelect(PifRc522 *p_owner, PifRc522Uid *p_uid, uint8_t valid_bits)
{
	BOOL uid_complete, select_done, use_cascade_tag = FALSE;
	uint8_t cascade_level = 1;
	uint8_t count, check_bit, index, uid_index = 0, bytes_to_copy;
	int16_t known_bits;
	uint8_t buffer[9];		// SEL, NVB, 4 bytes of UID or the cascade tag, BCC, 2 bytes of CRC_A
	uint8_t buffer_used, rx_align, tx_last_bits;
	uint8_t *p_response, response_length;
	uint8_t coll;
	uint16_t collision_pos;

	if (!p_owner || !p_uid || valid_bits > 8 * PIF_RC522_MAX_UID_SIZE) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	if (!pifRc522_ClearRegBits(p_owner, RC522_REG_COLL, RC522_COLL_VALUES_AFTER_MASK)) {
		return _setStatus(p_owner, RC522_STATUS_BUS_ERROR);
	}

	uid_complete = FALSE;
	while (!uid_complete) {
		switch (cascade_level) {
		case 1:
			buffer[0] = RC522_PICC_CMD_SEL_CL1;
			uid_index = 0;
			use_cascade_tag = valid_bits && p_uid->size > 4;
			break;

		case 2:
			buffer[0] = RC522_PICC_CMD_SEL_CL2;
			uid_index = 3;
			use_cascade_tag = valid_bits && p_uid->size > 7;
			break;

		case 3:
			buffer[0] = RC522_PICC_CMD_SEL_CL3;
			uid_index = 6;
			use_cascade_tag = FALSE;
			break;

		default:
			return _setStatus(p_owner, RC522_STATUS_INTERNAL_ERROR);
		}

		known_bits = (int16_t)valid_bits - (int16_t)(8 * uid_index);
		if (known_bits < 0) known_bits = 0;

		index = 2;
		if (use_cascade_tag) buffer[index++] = RC522_PICC_CMD_CT;
		bytes_to_copy = (uint8_t)(known_bits / 8 + ((known_bits % 8) ? 1 : 0));
		if (bytes_to_copy) {
			uint8_t max_bytes = use_cascade_tag ? 3 : 4;	// the cascade tag takes one of the 4 bytes

			if (bytes_to_copy > max_bytes) bytes_to_copy = max_bytes;
			for (count = 0; count < bytes_to_copy; count++) buffer[index++] = p_uid->uid[uid_index + count];
		}
		if (use_cascade_tag) known_bits += 8;

		select_done = FALSE;
		while (!select_done) {
			if (known_bits >= 32) {
				// Whole UID known: the select frame, with the check byte and the CRC_A.
				buffer[1] = 0x70;		// NVB: 7 bytes of the frame are sent
				buffer[6] = buffer[2] ^ buffer[3] ^ buffer[4] ^ buffer[5];
				if (!pifRc522_CalculateCrc(p_owner, buffer, 7, &buffer[7])) {
					return _setStatus(p_owner, RC522_STATUS_BUS_ERROR);
				}
				tx_last_bits = 0;
				buffer_used = 9;
				p_response = &buffer[6];		// the SAK and its CRC_A land here
				response_length = 3;
			}
			else {
				// Anticollision frame: as much of the UID as is known so far.
				tx_last_bits = (uint8_t)(known_bits % 8);
				count = (uint8_t)(known_bits / 8);
				index = (uint8_t)(2 + count);
				buffer[1] = (uint8_t)((index << 4) | tx_last_bits);		// NVB
				buffer_used = (uint8_t)(index + (tx_last_bits ? 1 : 0));
				p_response = &buffer[index];
				response_length = (uint8_t)(sizeof(buffer) - index);
			}

			// The bits that come back line up with the bits that went out.
			rx_align = tx_last_bits;
			if (!pifRc522_WriteReg(p_owner, RC522_REG_BIT_FRAMING, (uint8_t)((rx_align << 4) | tx_last_bits))) {
				return _setStatus(p_owner, RC522_STATUS_BUS_ERROR);
			}

			if (pifRc522_TransceiveData(p_owner, buffer, buffer_used, p_response, &response_length,
					&tx_last_bits, rx_align, FALSE)) {
				if (known_bits >= 32) select_done = TRUE;
				else known_bits = 32;		// the whole UID of this level came back
			}
			else if (p_owner->_status == RC522_STATUS_COLLISION) {
				if (!pifRc522_ReadReg(p_owner, RC522_REG_COLL, &coll)) {
					return _setStatus(p_owner, RC522_STATUS_BUS_ERROR);
				}
				// Without a position there is nothing to pick a card by.
				if (coll & RC522_COLL_POS_NOT_VALID_MASK) return _setStatus(p_owner, RC522_STATUS_COLLISION);
				collision_pos = coll & RC522_COLL_POS_MASK;
				if (!collision_pos) collision_pos = 32;
				// The loop has to move on, or it would send the same frame for ever.
				if (collision_pos <= (uint16_t)known_bits) return _setStatus(p_owner, RC522_STATUS_INTERNAL_ERROR);
				// Take the card whose bit is 1 at the collision and go on with that bit known.
				known_bits = (int16_t)collision_pos;
				count = (uint8_t)(known_bits % 8);
				check_bit = (uint8_t)((known_bits - 1) % 8);
				index = (uint8_t)(1 + (known_bits / 8) + (count ? 1 : 0));
				buffer[index] |= (uint8_t)(1 << check_bit);
			}
			else return FALSE;
		}

		// The level is done: copy its 4 bytes of UID, less the cascade tag where there is one.
		index = (buffer[2] == RC522_PICC_CMD_CT) ? 3 : 2;
		bytes_to_copy = (buffer[2] == RC522_PICC_CMD_CT) ? 3 : 4;
		for (count = 0; count < bytes_to_copy; count++) p_uid->uid[uid_index + count] = buffer[index++];

		// The answer to a select is the SAK and its CRC_A, 3 whole bytes.
		if (response_length != 3 || tx_last_bits != 0) return _setStatus(p_owner, RC522_STATUS_ERROR);
		if (!pifRc522_CalculateCrc(p_owner, p_response, 1, &buffer[2])) {
			return _setStatus(p_owner, RC522_STATUS_BUS_ERROR);
		}
		if (buffer[2] != p_response[1] || buffer[3] != p_response[2]) {
			return _setStatus(p_owner, RC522_STATUS_CRC_WRONG);
		}

		// Bit 3 of the SAK says the UID goes on into the next cascade level.
		if (p_response[0] & 0x04) cascade_level++;
		else {
			uid_complete = TRUE;
			p_uid->sak = p_response[0];
		}
	}

	p_uid->size = (uint8_t)(3 * cascade_level + 1);
	return _setStatus(p_owner, RC522_STATUS_OK);
}

BOOL pifRc522_PiccHaltA(PifRc522 *p_owner)
{
	uint8_t buffer[4];

	buffer[0] = RC522_PICC_CMD_HLTA;
	buffer[1] = 0;
	if (!pifRc522_CalculateCrc(p_owner, buffer, 2, &buffer[2])) {
		return _setStatus(p_owner, RC522_STATUS_BUS_ERROR);
	}

	// A card that takes HLTA answers nothing at all, so the timer running out is the success here and
	// an answer means it did not halt.
	if (pifRc522_TransceiveData(p_owner, buffer, 4, NULL, NULL, NULL, 0, FALSE)) {
		return _setStatus(p_owner, RC522_STATUS_ERROR);
	}
	if (p_owner->_status == RC522_STATUS_TIMEOUT) return _setStatus(p_owner, RC522_STATUS_OK);
	return FALSE;
}

BOOL pifRc522_IsNewCardPresent(PifRc522 *p_owner)
{
	uint8_t atqa[2], size = sizeof(atqa);

	return pifRc522_PiccRequestA(p_owner, atqa, &size);
}

BOOL pifRc522_ReadCardSerial(PifRc522 *p_owner)
{
	PifRc522Uid uid;

	memset(&uid, 0, sizeof(uid));
	if (!pifRc522_PiccSelect(p_owner, &uid, 0)) return FALSE;
	p_owner->_uid = uid;
	return TRUE;
}

PifRc522PiccType pifRc522_GetPiccType(uint8_t sak)
{
	// Bit 2 up means the UID is not complete, whatever the rest of the SAK says.
	if (sak & 0x04) return RC522_PICC_TYPE_NOT_COMPLETE;

	switch (sak & 0x7F) {
	case 0x04:	return RC522_PICC_TYPE_NOT_COMPLETE;
	case 0x09:	return RC522_PICC_TYPE_MIFARE_MINI;
	case 0x08:	return RC522_PICC_TYPE_MIFARE_1K;
	case 0x18:	return RC522_PICC_TYPE_MIFARE_4K;
	case 0x00:	return RC522_PICC_TYPE_MIFARE_UL;
	case 0x10:
	case 0x11:	return RC522_PICC_TYPE_MIFARE_PLUS;
	case 0x01:	return RC522_PICC_TYPE_TNP3XXX;
	case 0x20:	return RC522_PICC_TYPE_ISO_14443_4;
	case 0x40:	return RC522_PICC_TYPE_ISO_18092;
	default:	return RC522_PICC_TYPE_UNKNOWN;
	}
}

const char* pifRc522_GetPiccTypeName(PifRc522PiccType type)
{
	switch (type) {
	case RC522_PICC_TYPE_ISO_14443_4:		return "ISO/IEC 14443-4";
	case RC522_PICC_TYPE_ISO_18092:			return "ISO/IEC 18092 (NFC)";
	case RC522_PICC_TYPE_MIFARE_MINI:		return "MIFARE Mini";
	case RC522_PICC_TYPE_MIFARE_1K:			return "MIFARE 1KB";
	case RC522_PICC_TYPE_MIFARE_4K:			return "MIFARE 4KB";
	case RC522_PICC_TYPE_MIFARE_UL:			return "MIFARE Ultralight";
	case RC522_PICC_TYPE_MIFARE_PLUS:		return "MIFARE Plus";
	case RC522_PICC_TYPE_MIFARE_DESFIRE:	return "MIFARE DESFire";
	case RC522_PICC_TYPE_TNP3XXX:			return "MIFARE TNP3XXX";
	case RC522_PICC_TYPE_NOT_COMPLETE:		return "SAK indicates UID is not complete";
	default:								return "Unknown type";
	}
}

BOOL pifRc522_MifareAuthenticate(PifRc522 *p_owner, PifRc522PiccCommand command, uint8_t block_addr,
		PifRc522Key *p_key, PifRc522Uid *p_uid)
{
	uint8_t buffer[12];
	uint8_t i, value;

	if (!p_owner || !p_key || !p_uid || p_uid->size < 4 ||
			(command != RC522_PICC_CMD_MF_AUTH_KEY_A && command != RC522_PICC_CMD_MF_AUTH_KEY_B)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	buffer[0] = (uint8_t)command;
	buffer[1] = block_addr;
	for (i = 0; i < PIF_RC522_KEY_SIZE; i++) buffer[2 + i] = p_key->key[i];
	// The authentication takes the last 4 bytes of the UID, whatever its length.
	for (i = 0; i < 4; i++) buffer[8 + i] = p_uid->uid[p_uid->size - 4 + i];

	if (!pifRc522_CommunicateWithPicc(p_owner, RC522_CMD_MF_AUTHENT, RC522_WAIT_IRQ_AUTHENT, buffer,
			sizeof(buffer), NULL, NULL, NULL, 0, FALSE)) return FALSE;

	// The cipher running is what says the key was taken.
	if (!pifRc522_ReadReg(p_owner, RC522_REG_STATUS2, &value)) return _setStatus(p_owner, RC522_STATUS_BUS_ERROR);
	if (!(value & RC522_S2_MF_CRYPTO1_ON_MASK)) return _setStatus(p_owner, RC522_STATUS_ERROR);
	return TRUE;
}

void pifRc522_StopCrypto1(PifRc522 *p_owner)
{
	pifRc522_ClearRegBits(p_owner, RC522_REG_STATUS2, RC522_S2_MF_CRYPTO1_ON_MASK);
}

BOOL pifRc522_MifareRead(PifRc522 *p_owner, uint8_t block_addr, uint8_t *p_buffer, uint8_t *p_size)
{
	if (!p_owner || !p_buffer || !p_size) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (*p_size < PIF_RC522_READ_SIZE) return _setStatus(p_owner, RC522_STATUS_NO_ROOM);

	p_buffer[0] = RC522_PICC_CMD_MF_READ;
	p_buffer[1] = block_addr;
	if (!pifRc522_CalculateCrc(p_owner, p_buffer, 2, &p_buffer[2])) {
		return _setStatus(p_owner, RC522_STATUS_BUS_ERROR);
	}
	return pifRc522_TransceiveData(p_owner, p_buffer, 4, p_buffer, p_size, NULL, 0, TRUE);
}

BOOL pifRc522_MifareWrite(PifRc522 *p_owner, uint8_t block_addr, uint8_t *p_data, uint8_t size)
{
	uint8_t buffer[2];

	if (!p_owner || !p_data || size != PIF_RC522_BLOCK_SIZE) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	// A write is two frames: the command, acknowledged, and then the data.
	buffer[0] = RC522_PICC_CMD_MF_WRITE;
	buffer[1] = block_addr;
	if (!_mifareTransceive(p_owner, buffer, 2, FALSE)) return FALSE;
	return _mifareTransceive(p_owner, p_data, size, FALSE);
}

BOOL pifRc522_MifareUltralightWrite(PifRc522 *p_owner, uint8_t page, uint8_t *p_data, uint8_t size)
{
	uint8_t buffer[6];

	if (!p_owner || !p_data || size != 4) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	buffer[0] = RC522_PICC_CMD_UL_WRITE;
	buffer[1] = page;
	memcpy(&buffer[2], p_data, 4);
	return _mifareTransceive(p_owner, buffer, sizeof(buffer), FALSE);
}

BOOL pifRc522_MifareDecrement(PifRc522 *p_owner, uint8_t block_addr, int32_t delta)
{
	return _mifareTwoStep(p_owner, RC522_PICC_CMD_MF_DECREMENT, block_addr, delta);
}

BOOL pifRc522_MifareIncrement(PifRc522 *p_owner, uint8_t block_addr, int32_t delta)
{
	return _mifareTwoStep(p_owner, RC522_PICC_CMD_MF_INCREMENT, block_addr, delta);
}

BOOL pifRc522_MifareRestore(PifRc522 *p_owner, uint8_t block_addr)
{
	// Restore takes no operand, but the card still wants the 4 bytes of one.
	return _mifareTwoStep(p_owner, RC522_PICC_CMD_MF_RESTORE, block_addr, 0);
}

BOOL pifRc522_MifareTransfer(PifRc522 *p_owner, uint8_t block_addr)
{
	uint8_t buffer[2];

	buffer[0] = RC522_PICC_CMD_MF_TRANSFER;
	buffer[1] = block_addr;
	return _mifareTransceive(p_owner, buffer, sizeof(buffer), FALSE);
}

BOOL pifRc522_MifareGetValue(PifRc522 *p_owner, uint8_t block_addr, int32_t *p_value)
{
	uint8_t buffer[PIF_RC522_READ_SIZE];
	uint8_t size = sizeof(buffer);

	if (!p_value) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!pifRc522_MifareRead(p_owner, block_addr, buffer, &size)) return FALSE;

	// A value block holds the value, its complement and the value again. A block that is not one would
	// give a number that means nothing.
	if (buffer[0] != (uint8_t)~buffer[4] || buffer[1] != (uint8_t)~buffer[5] ||
			buffer[2] != (uint8_t)~buffer[6] || buffer[3] != (uint8_t)~buffer[7] ||
			memcmp(buffer, &buffer[8], 4)) {
		return _setStatus(p_owner, RC522_STATUS_ERROR);
	}

	*p_value = (int32_t)(((uint32_t)buffer[3] << 24) | ((uint32_t)buffer[2] << 16) |
			((uint32_t)buffer[1] << 8) | buffer[0]);
	return TRUE;
}

BOOL pifRc522_MifareSetValue(PifRc522 *p_owner, uint8_t block_addr, int32_t value)
{
	uint8_t buffer[PIF_RC522_BLOCK_SIZE];

	buffer[0] = buffer[8] = (uint8_t)(value & 0xFF);
	buffer[1] = buffer[9] = (uint8_t)((value >> 8) & 0xFF);
	buffer[2] = buffer[10] = (uint8_t)((value >> 16) & 0xFF);
	buffer[3] = buffer[11] = (uint8_t)((value >> 24) & 0xFF);
	buffer[4] = (uint8_t)~buffer[0];
	buffer[5] = (uint8_t)~buffer[1];
	buffer[6] = (uint8_t)~buffer[2];
	buffer[7] = (uint8_t)~buffer[3];
	buffer[12] = buffer[14] = block_addr;
	buffer[13] = buffer[15] = (uint8_t)~block_addr;

	return pifRc522_MifareWrite(p_owner, block_addr, buffer, sizeof(buffer));
}

BOOL pifRc522_StartDetect(PifRc522 *p_owner, uint16_t period1ms)
{
	if (!p_owner || !period1ms) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!p_owner->_p_task) {
		pif_error = E_NOT_SET_TASK;
		return FALSE;
	}

	if (!pifTask_ChangePeriod(p_owner->_p_task, period1ms * 1000UL)) return FALSE;
	p_owner->__card_present = FALSE;
	p_owner->__miss_count = 0;
	pifTask_Resume(p_owner->_p_task);
	return TRUE;
}

void pifRc522_StopDetect(PifRc522 *p_owner)
{
	if (!p_owner->_p_task) return;

	pifTask_Pause(p_owner->_p_task);
	// A card that was there is dropped rather than reported as gone the next time polling starts.
	p_owner->__card_present = FALSE;
	p_owner->__miss_count = 0;
}
