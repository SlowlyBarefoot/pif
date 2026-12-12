// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_sd.h
 * @brief SD or microSD card as a block device of 512-byte sectors, on whichever bus it is wired to.
 *
 * A card speaks one of two buses. In SPI mode it is a plain SPI slave and the host drives every byte itself;
 * in SD mode (what an STM32 calls its SDIO or SDMMC peripheral) it has a bus of its own with a hardware command
 * engine and a CRC on the data. pif_sd_spi and pif_sd_sdio attach a card on either one. Both fill in a PifSd,
 * which is what a client keeps a pointer to, so a file system or a logger works the same on both.
 *
 * What a client does: pifSd_Start() wakes the card and finds what it is, then pifSd_Read() and pifSd_Write()
 * move whole sectors. PIF_SD_SECTOR_SIZE is 512 whatever the card says, which is what every SD card gives and
 * what pifSd_Start() asks a standard capacity one for.
 *
 * pifSd_Read() and pifSd_Write() wait for the card with the CPU held: a write can keep it busy for 100ms or
 * more now and then. Call them from a task that may be held that long, never from a control loop.
 *
 * A task that cannot be held that long does not have to be. pifSd_IsBusy() says whether the card is still
 * storing what it was given last and comes straight back, so a round can be given up instead of spent
 * waiting. pifSd_StartWrite() goes a step further: it sends one sector and comes back while the card is
 * storing it, leaving the bus free meanwhile. A bus module does not have to offer either: where it does
 * not, they answer E_CANNOT_USE.
 *
 * The timeouts count pif_cumulative_timer1ms, so pif_sigTimer1ms() must run.
 */
#ifndef PIF_SD_H
#define PIF_SD_H


#include "core/pif.h"


#define PIF_SD_SECTOR_SIZE		512


/**
 * @brief What card was found.
 */
typedef enum EnPifSdType
{
	PIF_SDT_NONE		= 0,	///< None, or not started
	PIF_SDT_SDSC_V1		= 1,	///< Standard capacity, version 1: byte addresses
	PIF_SDT_SDSC_V2		= 2,	///< Standard capacity, version 2: byte addresses
	PIF_SDT_SDHC		= 3		///< High or extended capacity: block addresses
} PifSdType;

/**
 * @brief Which bus the card is on.
 */
typedef enum EnPifSdBus
{
	PIF_SDB_SPI			= 0,	///< SPI mode, pif_sd_spi
	PIF_SDB_SDIO		= 1		///< SD mode on an SDIO or SDMMC peripheral, pif_sd_sdio
} PifSdBus;

/**
 * @brief Step that failed last, for a message to the user. A step belongs to the bus that uses it: CMD58 is
 *        sent in SPI mode only, CMD2, CMD3 and CMD7 in SD mode only.
 */
typedef enum EnPifSdStep
{
	PIF_SDS_NONE		= 0,
	PIF_SDS_CMD0		= 1,	///< No answer at all: usually no card
	PIF_SDS_CMD8		= 2,	///< Interface condition
	PIF_SDS_ACMD41		= 3,	///< The card did not become ready
	PIF_SDS_CMD58		= 4,	///< OCR, SPI mode
	PIF_SDS_CMD2		= 5,	///< CID, SD mode
	PIF_SDS_CMD3		= 6,	///< Relative card address, SD mode
	PIF_SDS_CMD9		= 7,	///< CSD, where the capacity comes from
	PIF_SDS_CMD7		= 8,	///< Selecting the card, SD mode
	PIF_SDS_CMD16		= 9,	///< Block length of a standard capacity card
	PIF_SDS_READ		= 10,
	PIF_SDS_WRITE		= 11,
	PIF_SDS_COUNT		= 12	///< Number of steps, for a table of texts
} PifSdStep;

struct StPifSd;
typedef struct StPifSd PifSd;

/**
 * @class StPifSdOps
 * @brief Functions the bus module gives to implement a PifSd.
 *
 * start, read and write are required. start_write and is_busy are the two that do not wait for the card,
 * and a bus module may leave them out; start_write needs is_busy, since nothing else says when the sector
 * has been stored. What is left NULL answers E_CANNOT_USE.
 */
typedef struct StPifSdOps
{
	BOOL (*start)(PifSd *p_owner);	///< Wakes the card and fills in _type, _sectors and the rest, which pifSd_Start() has cleared.
	BOOL (*read)(PifSd *p_owner, uint32_t sector, uint8_t *p_data, uint32_t count);	///< Reads count sectors. pifSd_Read() has checked the request.
	BOOL (*write)(PifSd *p_owner, uint32_t sector, const uint8_t *p_data, uint32_t count);	///< Writes count sectors and waits until the card has stored them.
	BOOL (*start_write)(PifSd *p_owner, uint32_t sector, const uint8_t *p_data);	///< Sends one sector and comes back without waiting for the card to store it. pifSd_StartWrite() has checked the request.
	BOOL (*is_busy)(PifSd *p_owner, BOOL *p_busy);	///< Says whether the card is still storing, without waiting. On its own: a bus module may have this and not start_write.
} PifSdOps;

/**
 * @class StPifSd
 * @brief A card as its clients see it, whichever bus it is on.
 */
struct StPifSd
{
	// Public Member Variable
	PifContext *p_context;			///< Free for the port, such as its bus handle
	uint16_t init_timeout;			///< Longest the card may take to become ready, in ms. 1000 by default.
	uint16_t read_timeout;			///< Longest a sector may take to come, in ms. 200 by default.
	uint16_t write_timeout;			///< Longest the card may stay busy after a sector, in ms. 500 by default.

	// Read-only Member Variable
	PifId _id;						///< Instance ID
	PifSdBus _bus;					///< Bus the card is on
	PifSdType _type;				///< What pifSd_Start() found
	uint32_t _sectors;				///< Capacity in sectors
	uint32_t _ocr;					///< OCR register, 0 for a version 1 card in SPI mode
	uint16_t _rca;					///< Relative card address, SD mode only, 0 in SPI mode
	uint8_t _bus_width;				///< Lines the data goes over: 1 in SPI mode, 1 or 4 in SD mode
	PifSdStep _fail_step;			///< Step that failed last, PIF_SDS_NONE after a success
	uint32_t _fail_resp;			///< What the card answered at that step: in SPI mode the R1 byte, or the data response of the sector a write would not take (0x0B not whole, 0x0D refused), 0xFF when nothing answered; in SD mode the card status. 0 after a success.
	uint32_t _refused;				///< Times pifSd_StartWrite() came back without the sector, since the card started. Each one is a client that falls back to a call which waits for the card, so this is what a round that took far longer than the others is counted by.

	// Private Member Variable
	const PifSdOps *__p_ops;
};


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Sets up the card part of a bus module. A bus module calls it from its own Init, a client does not.
 *        No card access yet: pifSd_Start() does that.
 * @param p_owner Pointer to the card embedded in the instance of the bus module.
 * @param id Object id, or `PIF_ID_AUTO` to allocate automatically.
 * @param bus Bus the card is on.
 * @param p_ops Functions of the bus module. They must stay valid while the card is used.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set to E_INVALID_PARAM.
 */
BOOL pifSd_Init(PifSd *p_owner, PifId id, PifSdBus bus, const PifSdOps *p_ops);

/**
 * @brief Wakes the card and finds its type and capacity. Call it again after a card change.
 * @param p_owner Pointer to the instance.
 * @return `TRUE` when a card is ready, otherwise `FALSE` with _fail_step and pif_error set: E_CANNOT_FOUND when
 *         nothing answers at all, E_TIMEOUT when the card did not become ready, E_ACCESS_FAILED for a refused
 *         command, E_WRONG_DATA for a voltage range the card does not take.
 */
BOOL pifSd_Start(PifSd *p_owner);

/**
 * @brief Reads sectors.
 * @param p_owner Pointer to the instance.
 * @param sector First sector.
 * @param p_data count * 512 bytes.
 * @param count Number of sectors.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set: E_INVALID_STATE without a started card,
 *         E_INVALID_PARAM past the end, E_ACCESS_FAILED for a refused command, E_TIMEOUT when no data came.
 */
BOOL pifSd_Read(PifSd *p_owner, uint32_t sector, uint8_t *p_data, uint32_t count);

/**
 * @brief Writes sectors and waits until the card has stored them.
 * @param p_owner Pointer to the instance.
 * @param sector First sector.
 * @param p_data count * 512 bytes.
 * @param count Number of sectors.
 * @return `TRUE` on success, otherwise `FALSE` with pif_error set as pifSd_Read() does, and E_WRONG_DATA when
 *         the card rejected a sector.
 */
BOOL pifSd_Write(PifSd *p_owner, uint32_t sector, const uint8_t *p_data, uint32_t count);

/**
 * @brief Asks whether the card is still storing what it was given last, and comes straight back.
 *
 * A write leaves a card busy for a few milliseconds, and now and then for a hundred or more while it tidies
 * itself up, which it may also go off and do between two writes. A caller that would rather do something
 * else than sit through that asks first, gives the round up while the answer is TRUE, and does the work on
 * a later one. It costs one byte in SPI mode and one command in SD mode, and neither waits for the card.
 *
 * It is the state of the card itself, and it is what follows a sector sent by pifSd_StartWrite(). A bus
 * module may offer it without pifSd_StartWrite(), and pif_sd_sdio does.
 * @param p_owner Pointer to the instance.
 * @param p_busy Where the answer goes: TRUE while the card is still storing.
 * @return `TRUE` when the card answered, otherwise `FALSE` with pif_error set: E_CANNOT_USE when the bus
 *         module cannot ask without waiting, E_INVALID_STATE without a started card, E_TIMEOUT when the card
 *         said nothing and E_ACCESS_FAILED when what it said carried an error of its own.
 */
BOOL pifSd_IsBusy(PifSd *p_owner, BOOL *p_busy);

/**
 * @brief Sends one sector and comes back while the card is still storing it, with the bus free meanwhile.
 *
 * This is pifSd_Write() of a single sector with the wait at the end left out. The card goes on storing it
 * after the call comes back, and pifSd_IsBusy() is what says when it is done; a call that holds the CPU
 * waits for it as it always does, so nothing has to be seen over before the card is used again.
 *
 * The card is not stood over at the start either: called while the card is still storing an earlier sector,
 * it comes straight back with E_INVALID_STATE rather than wait, so ask pifSd_IsBusy() first. One sector at
 * a time, not a run of them: a run is what pifSd_Write() holds the CPU for, and it is faster at it.
 * @param p_owner Pointer to the instance.
 * @param sector Sector.
 * @param p_data 512 bytes. The card has them by the time this comes back, so they need not stay.
 * @return `TRUE` when the card took the sector, otherwise `FALSE` with _fail_step and pif_error set:
 *         E_CANNOT_USE when the bus module has no such path, E_INVALID_STATE when the card is still storing
 *         an earlier sector, and what pifSd_Write() sets otherwise.
 */
BOOL pifSd_StartWrite(PifSd *p_owner, uint32_t sector, const uint8_t *p_data);

/**
 * @brief The command argument a sector is addressed by: the byte address on a standard capacity card, the
 *        sector itself on a high capacity one. A bus module that builds CMD17 or CMD24 itself needs this; one
 *        that hands the sector to a peripheral driver which converts it already does not.
 * @param p_owner Pointer to the instance.
 * @param sector Sector.
 * @return Argument of the command.
 */
uint32_t pifSd_Address(PifSd *p_owner, uint32_t sector);

/**
 * @brief Capacity from the 16 bytes of a CSD register, in sectors. Both CSD versions are read. A bus module
 *        uses this whichever way it got the register: the layout is the same on both buses.
 * @param p_csd The 16 bytes, highest first, as CMD9 gives them.
 * @return Capacity in sectors.
 */
uint32_t pifSd_SectorsFromCsd(const uint8_t *p_csd);

/**
 * @brief Notes a failed step and sets pif_error. A bus module uses this; a client only reads _fail_step.
 * @param p_owner Pointer to the instance.
 * @param step Step that failed.
 * @param resp What the card answered at that step, for _fail_resp.
 * @param error Error for pif_error.
 * @return `FALSE`, so that a bus module can return it straight away.
 */
BOOL pifSd_Fail(PifSd *p_owner, PifSdStep step, uint32_t resp, PifError error);

#ifdef __cplusplus
}
#endif


#endif	// PIF_SD_H
