// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_sd_sdio.h
 * @brief Attaches an SD card on its own bus: the SD mode of the card protocol behind a PifSd.
 *
 * SD mode is the bus the card is made for, which an STM32 calls SDIO or SDMMC and an ESP32 SDMMC. Next to SPI
 * mode (pif_sd_spi) it gives four data lines instead of one and a CRC on the data that the peripheral checks
 * by itself, so the same clock carries about four times as much and a sector that arrived wrong is noticed.
 *
 * The split with the port follows what the hardware does. A peripheral has a command engine and a data path of
 * its own, so the port gives four actions: act_command sends one command and brings back its answer, act_read
 * and act_write move sectors through the data path, and act_set_bus sets the clock and the number of lines.
 * The protocol on top of them is this module, written from the SD Physical Layer Simplified Specification:
 * CMD0, CMD8 (version 2?), ACMD41 until the card is powered up, CMD2 (CID), CMD3 (the address the card is
 * spoken to by from then on), CMD9 (capacity), CMD7 (select), ACMD6 (four lines) and CMD16 for a standard
 * capacity card. SDSC version 1 and 2 and SDHC/SDXC are taken; MMC is not.
 *
 * pifSd_IsBusy() is CMD13 and nothing else, so every port has it without doing anything for it: the command
 * engine is all it needs. pifSd_StartWrite() asks more. A sector goes out through act_write, so a port whose
 * act_write waits for the card cannot hand one over and walk away; one that waits for the card before each
 * transfer instead of after it can, and says so with write_no_wait. Then pifSd_Write() does the waiting here,
 * with CMD13, and pifSd_StartWrite() leaves it to pifSd_IsBusy(). A port that does not set it loses nothing
 * and answers E_CANNOT_USE.
 *
 * A port built on a vendor driver that already does its own card identification, such as the HAL_SD of an
 * STM32, has two ways open: let that driver do everything and give its sector functions as act_read and
 * act_write, in which case act_command only has to carry the commands this module sends during the start-up; or
 * drive the peripheral registers directly, which is what act_command is shaped for.
 *
 * A client uses the card through &sd_sdio.parent with the pifSd_ functions, which say what the timing costs are.
 */
#ifndef PIF_SD_SDIO_H
#define PIF_SD_SDIO_H


#include "storage/pif_sd.h"


/// Clock the start-up runs at, in Hz. The card takes 400kHz at most until it has been identified.
#define PIF_SD_SDIO_START_CLOCK		400000

/// Full clock asked for after the start-up, in Hz. 25MHz is what every SD card takes in its default speed mode.
#define PIF_SD_SDIO_FULL_CLOCK		25000000


/**
 * @brief Shape of the answer a command is given. The port waits for the one it is told and reports a card that
 *        said nothing, or answered with a broken CRC, as a failure.
 */
typedef enum EnPifSdioResp
{
	PIF_SDIO_RESP_NONE	= 0,	///< No answer at all (CMD0). p_resp is not touched.
	PIF_SDIO_RESP_R1	= 1,	///< 48-bit: the card status. One word.
	PIF_SDIO_RESP_R1B	= 2,	///< R1, and the card holds the data line busy afterwards, which the port waits out. One word.
	PIF_SDIO_RESP_R2	= 3,	///< 136-bit: a CID or CSD register (CMD2, CMD9). Four words, highest first.
	PIF_SDIO_RESP_R3	= 4,	///< 48-bit: the OCR, with no CRC of its own (ACMD41). One word.
	PIF_SDIO_RESP_R6	= 5,	///< 48-bit: the published relative card address (CMD3). One word.
	PIF_SDIO_RESP_R7	= 6		///< 48-bit: the interface condition echoed back (CMD8). One word.
} PifSdioResp;

struct StPifSdSdio;
typedef struct StPifSdSdio PifSdSdio;

/**
 * @brief Sends one command and waits for its answer.
 * @param p_owner Pointer to the instance.
 * @param cmd Command index, 0 to 63.
 * @param arg The 32-bit argument.
 * @param resp Answer to wait for.
 * @param p_resp Takes the answer: one word, four for PIF_SDIO_RESP_R2, nothing for PIF_SDIO_RESP_NONE.
 * @return TRUE when the answer came. FALSE when the card said nothing, which is how a card that is not there
 *         is found, or when the answer was broken; pif_error says which, E_TIMEOUT or E_WRONG_DATA.
 *
 * A PIF_SDIO_RESP_R3 answer, the OCR of ACMD41, carries no CRC: its CRC field is all ones. A peripheral that
 * checks the CRC of a response therefore reports every R3 as a CRC failure, and a port that reads that as
 * "the answer was broken" makes ACMD41 never succeed and every card look absent. For an R3 the CRC verdict
 * says nothing and only "nothing answered" is a failure. R2 is not like this: a CID and a CSD do carry a CRC.
 */
typedef BOOL (*PifActSdioCommand)(PifSdSdio *p_owner, uint8_t cmd, uint32_t arg, PifSdioResp resp,
		uint32_t *p_resp);

/**
 * @brief Reads count sectors of 512 bytes through the data path, with the read command the peripheral needs,
 *        and waits until they are there.
 * @param p_owner Pointer to the instance.
 * @param sector First sector, as a plain sector number. A port that builds the command itself turns it into the
 *        argument with pifSd_Address(&p_owner->parent, sector); one that hands it to a driver which converts it
 *        for a standard capacity card passes it on as it is.
 * @param p_data count * 512 bytes.
 * @param count Number of sectors.
 * @return TRUE on success, otherwise FALSE with pif_error set.
 */
typedef BOOL (*PifActSdioRead)(PifSdSdio *p_owner, uint32_t sector, uint8_t *p_data, uint32_t count);

/**
 * @brief Writes count sectors of 512 bytes, as PifActSdioRead() reads, and waits until the card has stored them.
 *
 * A port that would rather not wait for the card at the end sets write_no_wait and waits for it before each
 * transfer instead, read and write alike, which is where a card still storing one has to be waited for in any
 * case. Then this comes back with the last sector still being stored and the bus free; pifSd_Write() waits
 * that out itself, and pifSd_StartWrite() becomes possible. Each sector of a run must still be waited for
 * before the next goes out: only the last one is left with the card.
 * @param p_owner Pointer to the instance.
 * @param sector First sector, as PifActSdioRead() takes it.
 * @param p_data count * 512 bytes.
 * @param count Number of sectors.
 * @return TRUE on success, otherwise FALSE with pif_error set.
 */
typedef BOOL (*PifActSdioWrite)(PifSdSdio *p_owner, uint32_t sector, const uint8_t *p_data, uint32_t count);

/**
 * @brief Sets the clock and the number of data lines. It is called with the start-up clock on one line before
 *        the first command, and with the full clock and the width the card agreed to once it is identified. A
 *        port that cannot give the clock asked for gives the nearest one below it.
 * @param p_owner Pointer to the instance.
 * @param clock_hz Clock in Hz.
 * @param width Data lines: 1 or 4.
 */
typedef void (*PifActSdioSetBus)(PifSdSdio *p_owner, uint32_t clock_hz, uint8_t width);

/**
 * @class StPifSdSdio
 * @brief SD card on an SDIO or SDMMC peripheral. parent is the PifSd a client uses.
 */
struct StPifSdSdio
{
	// Public Member Variable
	PifSd parent;					///< Card as its clients see it. Must stay the first member.
	uint32_t clock_hz;				///< Clock to ask for once the card is identified. PIF_SD_SDIO_FULL_CLOCK by default.
	BOOL use_4bit;					///< Ask the card for four data lines. TRUE by default; FALSE leaves it on one, which is what a board that wired only DAT0 needs.
	BOOL write_no_wait;				///< The port's act_write comes back while the card is still storing the last sector, having waited for the card before the transfer instead. FALSE by default, and then pifSd_StartWrite() answers E_CANNOT_USE. A port sets it after pifSdSdio_Init().

	// Private Action Function
	PifActSdioCommand __act_command;
	PifActSdioRead __act_read;
	PifActSdioWrite __act_write;
	PifActSdioSetBus __act_set_bus;
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Sets the instance up. No card access yet: pifSd_Start() on &p_owner->parent does that.
 * @param p_owner Pointer to the instance.
 * @param id Object id, or `PIF_ID_AUTO` to allocate automatically.
 * @param act_command Sends a command.
 * @param act_read Reads sectors.
 * @param act_write Writes sectors.
 * @param act_set_bus Sets the clock and the width, or NULL when the port keeps the bus at the start-up clock on
 *        one line all the time. Without it the card is never asked for four lines.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set to E_INVALID_PARAM.
 */
BOOL pifSdSdio_Init(PifSdSdio *p_owner, PifId id, PifActSdioCommand act_command, PifActSdioRead act_read,
		PifActSdioWrite act_write, PifActSdioSetBus act_set_bus);

#ifdef __cplusplus
}
#endif


#endif	// PIF_SD_SDIO_H
