// SPDX-License-Identifier: BSD-3-Clause
// An MFRC522 in memory on a PifSpiPort, with up to two ISO/IEC 14443-3 Type A cards in its field.
// The chip part keeps the registers, the FIFO, the CRC_A unit, the interrupt request bits and the
// error and collision registers, and runs the transceive and authenticate commands. The card part
// answers REQA and WUPA, walks the bitwise anticollision loop of one or two cards, cascades a 7 byte
// UID over two levels, and takes the MIFARE Classic commands on a 1K memory.
#ifndef RC522_EMU_H
#define RC522_EMU_H

#include "communication/pif_spi.h"
#include "sensor/rfid/pif_rc522.h"

#include <stdio.h>
#include <string.h>


#define EMU_CARDS			2			// Cards that may be in the field at once
#define EMU_BLOCKS			64			// MIFARE Classic 1K
#define EMU_UID_BITS		40			// 4 bytes of UID and the check byte of one cascade level

// What the chip leaves in the FIFO after the self test. The real one depends on the firmware; this
// only has to be something the test can recognize.
#define EMU_SELF_TEST_SEED	0x5A


typedef enum
{
	EMU_PICC_IDLE,		// In the field, answering REQA and WUPA
	EMU_PICC_READY,		// Picked up a REQA or WUPA, in the anticollision loop
	EMU_PICC_ACTIVE,	// Selected, taking commands
	EMU_PICC_HALT		// Halted: only WUPA brings it back
} EmuPiccState;

typedef struct
{
	BOOL present;
	uint8_t uid[7];
	uint8_t uid_size;		// 4 or 7
	uint8_t sak;			// SAK of the last cascade level
	uint8_t atqa[2];
	EmuPiccState state;
	uint8_t level;			// Cascade level it is waiting for, 1 or 2
} EmuPicc;

static PifSpiPort s_emu_port;

// The chip
static uint8_t s_emu_reg[0x40];
static uint8_t s_emu_fifo[PIF_RC522_FIFO_SIZE * 2];
static int s_emu_fifo_head, s_emu_fifo_len;
static uint8_t s_emu_version = 0x92;
static uint8_t s_emu_command;
static uint8_t s_emu_com_irq, s_emu_div_irq;
static uint8_t s_emu_error, s_emu_coll, s_emu_status2;
static uint8_t s_emu_rx_last_bits;
static uint16_t s_emu_crc;
static int s_emu_transceives;			// Frames sent to the cards since the last reset of the counters
static int s_emu_resets;				// Soft resets the chip was given
static unsigned long s_emu_accesses;	// Register accesses, which move the clock of pif along

// The cards
static EmuPicc s_emu_picc[EMU_CARDS];
static uint8_t s_emu_media[EMU_BLOCKS][PIF_RC522_BLOCK_SIZE];
static uint8_t s_emu_key_a[PIF_RC522_KEY_SIZE] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static uint8_t s_emu_key_b[PIF_RC522_KEY_SIZE] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
static int s_emu_auth_sector = -1;		// Sector the cipher is open on, -1 for none
static int s_emu_pending_cmd = -1;		// Command waiting for its data frame
static int s_emu_pending_block;
static int32_t s_emu_value_reg;			// Internal register of the card, for the value commands

// The answer being built, one bit an entry, as the air carries them: the low bit of a byte first.
static uint8_t s_emu_resp[PIF_RC522_FIFO_SIZE * 8];
static int s_emu_resp_len;


/**
 * CRC_A of ISO/IEC 14443-3: the reflected 0x1021 polynomial over a preset of 0x6363.
 */
static uint16_t _emuCrcA(const uint8_t *p_data, int size)
{
	uint16_t crc = 0x6363;
	uint8_t b;

	while (size-- > 0) {
		b = (uint8_t)(*p_data++ ^ (uint8_t)(crc & 0xFF));
		b = (uint8_t)(b ^ (uint8_t)(b << 4));
		crc = (uint16_t)((crc >> 8) ^ ((uint16_t)b << 8) ^ ((uint16_t)b << 3) ^ ((uint16_t)b >> 4));
	}
	return crc;
}

static int _emuBitOf(const uint8_t *p_data, int bit)
{
	return (p_data[bit / 8] >> (bit % 8)) & 1;
}

static void _emuPushByte(uint8_t data)
{
	int i;

	// A frame goes out low bit of the byte first.
	for (i = 0; i < 8; i++) s_emu_resp[s_emu_resp_len++] = (data >> i) & 1;
}

static void _emuPushBytes(const uint8_t *p_data, int size)
{
	int i;

	for (i = 0; i < size; i++) _emuPushByte(p_data[i]);
}

/**
 * Appends the CRC_A of a buffer to the answer, low byte first, as a frame carries it.
 */
static void _emuPushCrc(const uint8_t *p_data, int size)
{
	uint16_t crc = _emuCrcA(p_data, size);

	_emuPushByte((uint8_t)(crc & 0xFF));
	_emuPushByte((uint8_t)(crc >> 8));
}

/**
 * Puts the answer into the FIFO the way the receiver of the chip does, with its first bit at rx_align
 * of the first byte.
 */
static void _emuPackResponse(int rx_align)
{
	int total = rx_align + s_emu_resp_len;
	int i, pos;

	memset(s_emu_fifo, 0, sizeof(s_emu_fifo));
	s_emu_fifo_head = 0;
	for (i = 0; i < s_emu_resp_len; i++) {
		pos = rx_align + i;
		if (s_emu_resp[i]) s_emu_fifo[pos / 8] |= (uint8_t)(1 << (pos % 8));
	}
	s_emu_fifo_len = (total + 7) / 8;
	s_emu_rx_last_bits = (uint8_t)(total % 8);
}

/**
 * The 5 bytes a card answers with at one cascade level: 4 bytes of UID or the cascade tag and 3 of
 * them, and the check byte over the four.
 */
static BOOL _emuLevelBlock(EmuPicc *p_picc, uint8_t sel, uint8_t *p_block)
{
	if (p_picc->uid_size == 4) {
		if (sel != RC522_PICC_CMD_SEL_CL1) return FALSE;
		memcpy(p_block, p_picc->uid, 4);
	}
	else {
		if (sel == RC522_PICC_CMD_SEL_CL1) {
			p_block[0] = RC522_PICC_CMD_CT;
			memcpy(p_block + 1, p_picc->uid, 3);
		}
		else if (sel == RC522_PICC_CMD_SEL_CL2) memcpy(p_block, p_picc->uid + 3, 4);
		else return FALSE;
	}
	p_block[4] = (uint8_t)(p_block[0] ^ p_block[1] ^ p_block[2] ^ p_block[3]);
	return TRUE;
}

/**
 * SAK of a cascade level: bit 2 up while the UID goes on into the next one.
 */
static uint8_t _emuLevelSak(EmuPicc *p_picc, uint8_t sel)
{
	if (p_picc->uid_size == 7 && sel == RC522_PICC_CMD_SEL_CL1) return 0x04;
	return p_picc->sak;
}

static void _emuReqaWupa(uint8_t command)
{
	int c;
	EmuPicc *p_picc;
	BOOL any = FALSE;

	for (c = 0; c < EMU_CARDS; c++) {
		p_picc = &s_emu_picc[c];
		if (!p_picc->present) continue;
		if (p_picc->state == EMU_PICC_IDLE || p_picc->state == EMU_PICC_READY ||
				(command == RC522_PICC_CMD_WUPA && p_picc->state == EMU_PICC_HALT)) {
			p_picc->state = EMU_PICC_READY;
			p_picc->level = 1;
			if (!any) {
				// Both cards of the test carry the same ATQA, so the answers lie on top of each
				// other without a collision, as they do in the air.
				_emuPushBytes(p_picc->atqa, 2);
				any = TRUE;
			}
		}
		else if (p_picc->state == EMU_PICC_ACTIVE) p_picc->state = EMU_PICC_IDLE;
	}
	if (any) s_emu_auth_sector = -1;
}

static void _emuAnticollision(uint8_t *p_frame, uint8_t frame_len)
{
	uint8_t sel = p_frame[0], nvb = p_frame[1];
	int known_bits = ((nvb >> 4) - 2) * 8 + (nvb & 0x0F);
	uint8_t block[EMU_CARDS][5];
	BOOL answers[EMU_CARDS];
	int c, i, b, value, first = -1;
	BOOL any = FALSE;

	if (known_bits < 0 || known_bits > EMU_UID_BITS) return;

	for (c = 0; c < EMU_CARDS; c++) {
		EmuPicc *p_picc = &s_emu_picc[c];

		answers[c] = FALSE;
		if (!p_picc->present || p_picc->state != EMU_PICC_READY) continue;
		if (p_picc->level != (uint8_t)(sel == RC522_PICC_CMD_SEL_CL1 ? 1 : 2)) continue;
		if (!_emuLevelBlock(p_picc, sel, block[c])) continue;
		for (i = 0; i < known_bits; i++) {
			if (_emuBitOf(block[c], i) != _emuBitOf(&p_frame[2], i)) break;
		}
		if (i < known_bits) continue;
		answers[c] = TRUE;
		any = TRUE;
	}
	if (!any) return;

	if (known_bits == EMU_UID_BITS) {
		// A select: the whole block and its CRC_A came in, and the card answers with its SAK.
		uint8_t sak;

		if (frame_len != 9) return;
		if (_emuCrcA(p_frame, 7) != (uint16_t)(p_frame[7] | ((uint16_t)p_frame[8] << 8))) return;
		for (c = 0; c < EMU_CARDS; c++) {
			if (!answers[c]) continue;
			sak = _emuLevelSak(&s_emu_picc[c], sel);
			if (sak & 0x04) s_emu_picc[c].level = 2;
			else s_emu_picc[c].state = EMU_PICC_ACTIVE;
			_emuPushByte(sak);
			_emuPushCrc(&sak, 1);
			return;		// only the card that was picked out is left answering
		}
		return;
	}

	// Anticollision: every card that still matches sends the rest of its block, and the first bit
	// they do not agree on is the collision.
	for (b = known_bits; b < EMU_UID_BITS; b++) {
		value = -1;
		for (c = 0; c < EMU_CARDS; c++) {
			if (!answers[c]) continue;
			i = _emuBitOf(block[c], b);
			if (value < 0) value = i;
			else if (value != i) first = b;
		}
		if (first >= 0) break;
		s_emu_resp[s_emu_resp_len++] = (uint8_t)value;
	}
	if (first >= 0) {
		// With ValuesAfterColl cleared the chip drops everything from the collision on.
		for (b = first; b < EMU_UID_BITS; b++) s_emu_resp[s_emu_resp_len++] = 0;
		s_emu_error |= RC522_ERR_COLL_MASK;
		s_emu_coll = (uint8_t)((first + 1) & RC522_COLL_POS_MASK);
	}
}

static void _emuMifare(uint8_t *p_frame, uint8_t frame_len)
{
	int c, sector, block;
	EmuPicc *p_picc = NULL;
	uint8_t nak = 0x04;

	for (c = 0; c < EMU_CARDS; c++) {
		if (s_emu_picc[c].present && s_emu_picc[c].state == EMU_PICC_ACTIVE) p_picc = &s_emu_picc[c];
	}
	if (!p_picc) return;
	if (frame_len < 3) return;
	if (_emuCrcA(p_frame, frame_len - 2) !=
			(uint16_t)(p_frame[frame_len - 2] | ((uint16_t)p_frame[frame_len - 1] << 8))) return;

	// The second frame of a write or of a value command carries the data on its own.
	if (s_emu_pending_cmd >= 0) {
		int cmd = s_emu_pending_cmd;

		block = s_emu_pending_block;
		s_emu_pending_cmd = -1;
		if (cmd == RC522_PICC_CMD_MF_WRITE) {
			if (frame_len != PIF_RC522_BLOCK_SIZE + 2) return;
			memcpy(s_emu_media[block], p_frame, PIF_RC522_BLOCK_SIZE);
			s_emu_resp[s_emu_resp_len++] = 0;	// the 4 bit acknowledge, low bit first
			s_emu_resp[s_emu_resp_len++] = 1;
			s_emu_resp[s_emu_resp_len++] = 0;
			s_emu_resp[s_emu_resp_len++] = 1;
			return;
		}
		if (frame_len != 6) return;
		{
			int32_t operand = (int32_t)((uint32_t)p_frame[0] | ((uint32_t)p_frame[1] << 8) |
					((uint32_t)p_frame[2] << 16) | ((uint32_t)p_frame[3] << 24));
			int32_t value = (int32_t)((uint32_t)s_emu_media[block][0] | ((uint32_t)s_emu_media[block][1] << 8) |
					((uint32_t)s_emu_media[block][2] << 16) | ((uint32_t)s_emu_media[block][3] << 24));

			if (cmd == RC522_PICC_CMD_MF_INCREMENT) s_emu_value_reg = value + operand;
			else if (cmd == RC522_PICC_CMD_MF_DECREMENT) s_emu_value_reg = value - operand;
			else s_emu_value_reg = value;		// restore
		}
		return;		// the card says nothing to the operand
	}

	block = p_frame[1];
	sector = block / 4;

	switch (p_frame[0]) {
	case RC522_PICC_CMD_HLTA:
		if (frame_len == 4 && !p_frame[1]) {
			p_picc->state = EMU_PICC_HALT;
			s_emu_auth_sector = -1;
			s_emu_status2 &= (uint8_t)~RC522_S2_MF_CRYPTO1_ON_MASK;
		}
		return;		// a card that halts says nothing

	case RC522_PICC_CMD_MF_READ:
		if (block >= EMU_BLOCKS || sector != s_emu_auth_sector) break;
		_emuPushBytes(s_emu_media[block], PIF_RC522_BLOCK_SIZE);
		_emuPushCrc(s_emu_media[block], PIF_RC522_BLOCK_SIZE);
		return;

	case RC522_PICC_CMD_MF_WRITE:
	case RC522_PICC_CMD_MF_INCREMENT:
	case RC522_PICC_CMD_MF_DECREMENT:
	case RC522_PICC_CMD_MF_RESTORE:
		if (block >= EMU_BLOCKS || sector != s_emu_auth_sector) break;
		s_emu_pending_cmd = p_frame[0];
		s_emu_pending_block = block;
		s_emu_resp[s_emu_resp_len++] = 0;
		s_emu_resp[s_emu_resp_len++] = 1;
		s_emu_resp[s_emu_resp_len++] = 0;
		s_emu_resp[s_emu_resp_len++] = 1;
		return;

	case RC522_PICC_CMD_MF_TRANSFER:
		if (block >= EMU_BLOCKS || sector != s_emu_auth_sector) break;
		s_emu_media[block][0] = s_emu_media[block][8] = (uint8_t)(s_emu_value_reg & 0xFF);
		s_emu_media[block][1] = s_emu_media[block][9] = (uint8_t)((s_emu_value_reg >> 8) & 0xFF);
		s_emu_media[block][2] = s_emu_media[block][10] = (uint8_t)((s_emu_value_reg >> 16) & 0xFF);
		s_emu_media[block][3] = s_emu_media[block][11] = (uint8_t)((s_emu_value_reg >> 24) & 0xFF);
		s_emu_media[block][4] = (uint8_t)~s_emu_media[block][0];
		s_emu_media[block][5] = (uint8_t)~s_emu_media[block][1];
		s_emu_media[block][6] = (uint8_t)~s_emu_media[block][2];
		s_emu_media[block][7] = (uint8_t)~s_emu_media[block][3];
		s_emu_media[block][12] = s_emu_media[block][14] = (uint8_t)block;
		s_emu_media[block][13] = s_emu_media[block][15] = (uint8_t)~(uint8_t)block;
		s_emu_resp[s_emu_resp_len++] = 0;
		s_emu_resp[s_emu_resp_len++] = 1;
		s_emu_resp[s_emu_resp_len++] = 0;
		s_emu_resp[s_emu_resp_len++] = 1;
		return;

	default:
		break;
	}

	// Turned down: the 4 bit negative acknowledge.
	s_emu_resp[s_emu_resp_len++] = (nak >> 0) & 1;
	s_emu_resp[s_emu_resp_len++] = (nak >> 1) & 1;
	s_emu_resp[s_emu_resp_len++] = (nak >> 2) & 1;
	s_emu_resp[s_emu_resp_len++] = (nak >> 3) & 1;
}

static void _emuTransceive(void)
{
	uint8_t frame[PIF_RC522_FIFO_SIZE];
	uint8_t frame_len = (uint8_t)s_emu_fifo_len;
	uint8_t tx_last_bits = s_emu_reg[RC522_REG_BIT_FRAMING] & RC522_BF_TX_LAST_BITS_MASK;
	int rx_align = (s_emu_reg[RC522_REG_BIT_FRAMING] & RC522_BF_RX_ALIGN_MASK) >> 4;

	memcpy(frame, &s_emu_fifo[s_emu_fifo_head], frame_len);
	s_emu_fifo_head = 0;
	s_emu_fifo_len = 0;
	s_emu_resp_len = 0;
	s_emu_error = 0;
	s_emu_coll = RC522_COLL_POS_NOT_VALID_MASK;
	s_emu_rx_last_bits = 0;
	s_emu_transceives++;

	if (frame_len == 1 && tx_last_bits == 7) {
		if (frame[0] == RC522_PICC_CMD_REQA || frame[0] == RC522_PICC_CMD_WUPA) _emuReqaWupa(frame[0]);
	}
	else if (frame_len >= 2 && (frame[0] == RC522_PICC_CMD_SEL_CL1 || frame[0] == RC522_PICC_CMD_SEL_CL2 ||
			frame[0] == RC522_PICC_CMD_SEL_CL3)) {
		_emuAnticollision(frame, frame_len);
	}
	else _emuMifare(frame, frame_len);

	// The chip clears the start bit once the frame has gone out.
	s_emu_reg[RC522_REG_BIT_FRAMING] &= (uint8_t)~RC522_BF_START_SEND_MASK;

	if (!s_emu_resp_len) {
		// Nothing answered, so the timer of the chip runs down. The transceive command itself keeps
		// waiting for a frame, so no idle request comes with it and the timer one is what the driver
		// has to go by.
		s_emu_com_irq |= RC522_COM_IRQ_TIMER_MASK;
		return;
	}
	_emuPackResponse(rx_align);
	s_emu_com_irq |= RC522_COM_IRQ_RX_MASK | RC522_COM_IRQ_IDLE_MASK;
}

static void _emuAuthenticate(void)
{
	uint8_t frame[12];
	const uint8_t *p_key;
	EmuPicc *p_picc = NULL;
	int c, sector;

	if (s_emu_fifo_len != 12) {
		s_emu_com_irq |= RC522_COM_IRQ_TIMER_MASK;
		return;
	}
	memcpy(frame, &s_emu_fifo[s_emu_fifo_head], 12);
	s_emu_fifo_head = 0;
	s_emu_fifo_len = 0;

	for (c = 0; c < EMU_CARDS; c++) {
		if (s_emu_picc[c].present && s_emu_picc[c].state == EMU_PICC_ACTIVE) p_picc = &s_emu_picc[c];
	}
	p_key = frame[0] == RC522_PICC_CMD_MF_AUTH_KEY_B ? s_emu_key_b : s_emu_key_a;
	sector = frame[1] / 4;

	if (!p_picc || sector >= EMU_BLOCKS / 4 || memcmp(&frame[2], p_key, PIF_RC522_KEY_SIZE) ||
			memcmp(&frame[8], p_picc->uid + p_picc->uid_size - 4, 4)) {
		// A card that does not take the key says nothing at all, and the authentication runs on
		// until the timer stops it.
		s_emu_auth_sector = -1;
		s_emu_status2 &= (uint8_t)~RC522_S2_MF_CRYPTO1_ON_MASK;
		s_emu_com_irq |= RC522_COM_IRQ_TIMER_MASK;
		return;
	}
	s_emu_auth_sector = sector;
	s_emu_status2 |= RC522_S2_MF_CRYPTO1_ON_MASK;
	s_emu_com_irq |= RC522_COM_IRQ_IDLE_MASK;
}

static void _emuResetChip(void)
{
	memset(s_emu_reg, 0, sizeof(s_emu_reg));
	s_emu_reg[RC522_REG_MOD_WIDTH] = 0x26;
	s_emu_reg[RC522_REG_COLL] = RC522_COLL_VALUES_AFTER_MASK;	// what the chip starts with
	s_emu_fifo_head = s_emu_fifo_len = 0;
	s_emu_command = RC522_CMD_IDLE;
	s_emu_com_irq = s_emu_div_irq = 0;
	s_emu_error = 0;
	s_emu_coll = RC522_COLL_POS_NOT_VALID_MASK;
	s_emu_status2 = 0;
	s_emu_rx_last_bits = 0;
	s_emu_crc = 0;
	s_emu_auth_sector = -1;
	s_emu_pending_cmd = -1;
	s_emu_resets++;
}

static void _emuRunCommand(void)
{
	int i;

	switch (s_emu_command) {
	case RC522_CMD_SOFT_RESET:
		_emuResetChip();
		break;

	case RC522_CMD_MEM:
		s_emu_fifo_head = s_emu_fifo_len = 0;	// the 25 bytes go into the internal buffer
		break;

	case RC522_CMD_CALC_CRC:
		if ((s_emu_reg[RC522_REG_AUTO_TEST] & RC522_AT_SELF_TEST_MASK) == RC522_AT_SELF_TEST_ENABLE) {
			// The self test fills the FIFO with its digest instead.
			s_emu_fifo_head = 0;
			s_emu_fifo_len = PIF_RC522_FIFO_SIZE;
			for (i = 0; i < PIF_RC522_FIFO_SIZE; i++) s_emu_fifo[i] = (uint8_t)(EMU_SELF_TEST_SEED + i);
			break;
		}
		s_emu_crc = _emuCrcA(&s_emu_fifo[s_emu_fifo_head], s_emu_fifo_len);
		s_emu_div_irq |= RC522_DIV_IRQ_CRC_MASK;
		break;

	case RC522_CMD_MF_AUTHENT:
		_emuAuthenticate();
		break;

	default:
		break;
	}
}

static uint8_t _emuReadReg(uint8_t reg)
{
	uint8_t value;

	switch (reg) {
	case RC522_REG_COMMAND:		return s_emu_command;
	case RC522_REG_COM_IRQ:		return s_emu_com_irq;
	case RC522_REG_DIV_IRQ:		return s_emu_div_irq;
	case RC522_REG_ERROR:		return s_emu_error;
	case RC522_REG_STATUS2:		return s_emu_status2;
	case RC522_REG_CONTROL:		return s_emu_rx_last_bits;
	case RC522_REG_COLL:		return (uint8_t)(s_emu_coll | (s_emu_reg[RC522_REG_COLL] & RC522_COLL_VALUES_AFTER_MASK));
	case RC522_REG_CRC_RESULT_L:	return (uint8_t)(s_emu_crc & 0xFF);
	case RC522_REG_CRC_RESULT_H:	return (uint8_t)(s_emu_crc >> 8);
	case RC522_REG_VERSION:		return s_emu_version;
	case RC522_REG_FIFO_LEVEL:	return (uint8_t)s_emu_fifo_len;

	case RC522_REG_FIFO_DATA:
		if (!s_emu_fifo_len) return 0;
		value = s_emu_fifo[s_emu_fifo_head++];
		s_emu_fifo_len--;
		return value;

	default:
		return s_emu_reg[reg];
	}
}

static void _emuWriteReg(uint8_t reg, uint8_t data)
{
	switch (reg) {
	case RC522_REG_COMMAND:
		s_emu_command = data & RC522_CMD_COMMAND_MASK;
		_emuRunCommand();
		break;

	case RC522_REG_COM_IRQ:
		if (data & RC522_COM_IRQ_SET1_MASK) s_emu_com_irq |= (uint8_t)(data & RC522_COM_IRQ_ALL_MASK);
		else s_emu_com_irq &= (uint8_t)~(data & RC522_COM_IRQ_ALL_MASK);
		break;

	case RC522_REG_DIV_IRQ:
		if (data & RC522_DIV_IRQ_SET2_MASK) s_emu_div_irq |= (uint8_t)(data & 0x7F);
		else s_emu_div_irq &= (uint8_t)~(data & 0x7F);
		break;

	case RC522_REG_FIFO_DATA:
		if (s_emu_fifo_head + s_emu_fifo_len < (int)sizeof(s_emu_fifo)) {
			s_emu_fifo[s_emu_fifo_head + s_emu_fifo_len++] = data;
		}
		break;

	case RC522_REG_FIFO_LEVEL:
		if (data & RC522_FL_FLUSH_BUFFER_MASK) {
			s_emu_fifo_head = s_emu_fifo_len = 0;
			s_emu_error = 0;
		}
		break;

	case RC522_REG_STATUS2:
		s_emu_status2 = data;
		if (!(data & RC522_S2_MF_CRYPTO1_ON_MASK)) s_emu_auth_sector = -1;
		break;

	case RC522_REG_BIT_FRAMING:
		s_emu_reg[reg] = data;
		if ((data & RC522_BF_START_SEND_MASK) && s_emu_command == RC522_CMD_TRANSCEIVE) _emuTransceive();
		break;

	default:
		s_emu_reg[reg] = data;
		break;
	}
}

/**
 * The SPI frame of the chip: an address byte, then one byte a register access. A read sends the
 * address again for every byte it wants and the answers come one byte late.
 */
static void _emuSelect(PifSpiDevice *p_owner, BOOL select)
{
	// Every frame of this chip is one transfer, so there is nothing of one to keep for the next.
	(void)p_owner;
	(void)select;
}

static BOOL _emuTransfer(PifSpiPort *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
	uint8_t reg;
	size_t i;

	(void)p_owner;
	if (!p_write || !size) return TRUE;

	// The clock of pif only moves when something moves it, and every wait of the driver is on it.
	// This is far above what one exchange with a card costs, so it never ends one early, but it does
	// get a driver that is stuck in a poll out of it.
	if (++s_emu_accesses % 512 == 0) pif_sigTimer1ms();

	reg = (uint8_t)((p_write[0] >> 1) & 0x3F);
	if (p_write[0] & 0x80) {
		if (!p_read) return TRUE;
		p_read[0] = 0;		// the byte clocked out while the address goes in is not data
		for (i = 1; i < size; i++) p_read[i] = _emuReadReg(reg);
	}
	else {
		for (i = 1; i < size; i++) _emuWriteReg(reg, p_write[i]);
		if (p_read) memset(p_read, 0, size);
	}
	return TRUE;
}

static void _emuSetCard(int index, const uint8_t *p_uid, uint8_t uid_size, uint8_t sak)
{
	EmuPicc *p_picc = &s_emu_picc[index];

	memset(p_picc, 0, sizeof(EmuPicc));
	if (!p_uid) return;

	p_picc->present = TRUE;
	memcpy(p_picc->uid, p_uid, uid_size);
	p_picc->uid_size = uid_size;
	p_picc->sak = sak;
	p_picc->atqa[0] = uid_size == 4 ? 0x04 : 0x44;
	p_picc->atqa[1] = 0x00;
	p_picc->state = EMU_PICC_IDLE;
	p_picc->level = 1;
}

static void _emuResetCards(void)
{
	int b;

	memset(s_emu_picc, 0, sizeof(s_emu_picc));
	memset(s_emu_media, 0, sizeof(s_emu_media));
	for (b = 0; b < EMU_BLOCKS; b++) {
		if (b % 4 == 3) {
			// Sector trailer: key A, the access bits and key B.
			memcpy(s_emu_media[b], s_emu_key_a, PIF_RC522_KEY_SIZE);
			s_emu_media[b][6] = 0xFF;
			s_emu_media[b][7] = 0x07;
			s_emu_media[b][8] = 0x80;
			s_emu_media[b][9] = 0x69;
			memcpy(&s_emu_media[b][10], s_emu_key_b, PIF_RC522_KEY_SIZE);
		}
	}
	s_emu_auth_sector = -1;
	s_emu_pending_cmd = -1;
	s_emu_value_reg = 0;
}

static BOOL _emuInit(void)
{
	pifSpiPort_Clear(&s_emu_port);
	if (!pifSpiPort_Init(&s_emu_port, PIF_ID_AUTO, 2)) return FALSE;
	s_emu_port.act_select = _emuSelect;
	s_emu_port.act_transfer = _emuTransfer;
	s_emu_version = 0x92;
	_emuResetChip();
	_emuResetCards();
	s_emu_transceives = 0;
	s_emu_resets = 0;
	return TRUE;
}

static void _emuClear(void)
{
	pifSpiPort_Clear(&s_emu_port);
}

#endif  // RC522_EMU_H
