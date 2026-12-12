// SPDX-License-Identifier: BSD-3-Clause
// pif_sd_spi on an SD card in memory: the start-up of each card type, byte and block addresses, single and multiple
// block reads and writes, the write that does not wait for the card and the ask that follows it, and the
// failures: no card, a card that never gets ready, a rejected write, bad requests.
//
// The card sits on a PifSpiPort (pif_spi), so the clock it asks for and what happens when something else on the
// same bus is mid-conversation are tested here too.
#include "storage/pif_sd_spi.h"
#include "sd_spi_emu.h"


// Works regardless of NDEBUG, and reports where the failure happened.
#define CHECK(COND) \
    do { \
        if (!(COND)) { \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #COND); \
            s_failed = TRUE; \
            return; \
        } \
    } while (0)

static BOOL s_failed;
static PifSdSpi s_sd;
static PifSd *const s_p = &s_sd.parent;		// what a client of the card uses
static uint8_t s_buf[4 * PIF_SD_SECTOR_SIZE];


static uint32_t _timer1us(void)
{
    return 0;
}

static BOOL _setUp(EmuCardKind kind)
{
    _emuReset(kind);
    if (!_emuBus()) return FALSE;
    return pifSdSpi_Init(&s_sd, PIF_ID_AUTO, &s_emu_port, EMU_CARD);
}

static void _fill(uint8_t *p_data, size_t size, uint8_t seed)
{
    size_t i;

    for (i = 0; i < size; i++) p_data[i] = (uint8_t)(seed + i * 13);
}

static void testInitParams(void)
{
    CHECK(!pifSdSpi_Init(&s_sd, PIF_ID_AUTO, NULL, EMU_CARD) && pif_error == E_INVALID_PARAM);
    CHECK(_setUp(EMU_SDHC));
    CHECK(s_p->_type == PIF_SDT_NONE);
    // Nothing before a start.
    CHECK(!pifSd_Read(s_p, 0, s_buf, 1) && pif_error == E_INVALID_STATE);

    // The card is on the port now, and Clear() gives it back. The port then takes another device, which it
    // could not while both slots were full.
    CHECK(pifSdSpi_Clear(&s_sd));
    CHECK(pifSpiPort_AddDevice(&s_emu_port, PIF_ID_AUTO, 0, SDT_BUS, EMU_CARD));
    // Asking again changes nothing.
    CHECK(pifSdSpi_Clear(&s_sd));
}

static void testNoCard(void)
{
    CHECK(_setUp(EMU_NO_CARD));
    CHECK(!pifSd_Start(s_p));
    CHECK(pif_error == E_CANNOT_FOUND);
    CHECK(s_p->_fail_step == PIF_SDS_CMD0 && s_p->_type == PIF_SDT_NONE);
}

static void testSdhc(void)
{
    CHECK(_setUp(EMU_SDHC));
    CHECK(pifSd_Start(s_p));
    CHECK(s_p->_type == PIF_SDT_SDHC);
    CHECK(s_p->_sectors == EMU_SECTORS);
    CHECK(s_p->_ocr & (1UL << 30));
    CHECK(s_p->_fail_step == PIF_SDS_NONE);
    CHECK(s_emu_hz == PIF_SD_SPI_HZ);					// full clock after the start
    CHECK(s_emu_setups == 2);							// slow for the start-up, fast once: not once a transfer
    CHECK(s_emu_cmd_count[16] == 0);					// no block length on a high capacity card

    // One sector: block address.
    _fill(s_buf, PIF_SD_SECTOR_SIZE, 1);
    CHECK(pifSd_Write(s_p, 100, s_buf, 1));
    CHECK(!memcmp(s_emu_media[100], s_buf, PIF_SD_SECTOR_SIZE));
    memset(s_buf, 0, sizeof(s_buf));
    CHECK(pifSd_Read(s_p, 100, s_buf, 1));
    CHECK(s_buf[1] == (uint8_t)(1 + 13) && s_buf[511] == (uint8_t)(1 + 511 * 13));
}

static void testMultiBlock(void)
{
    uint8_t expect[4 * PIF_SD_SECTOR_SIZE];

    CHECK(_setUp(EMU_SDHC));
    CHECK(pifSd_Start(s_p));
    _fill(expect, sizeof(expect), 7);
    CHECK(pifSd_Write(s_p, 200, expect, 4));
    CHECK(s_emu_cmd_count[25] == 1 && s_emu_cmd_count[24] == 0);
    CHECK(!memcmp(s_emu_media[200], expect, sizeof(expect)));

    memset(s_buf, 0, sizeof(s_buf));
    CHECK(pifSd_Read(s_p, 200, s_buf, 4));
    CHECK(s_emu_cmd_count[18] == 1 && s_emu_cmd_count[12] == 1);
    CHECK(!memcmp(s_buf, expect, sizeof(expect)));

    // Still in step with the card after the stop: a single read right after.
    CHECK(pifSd_Read(s_p, 201, s_buf, 1));
    CHECK(!memcmp(s_buf, expect + PIF_SD_SECTOR_SIZE, PIF_SD_SECTOR_SIZE));
}

static void testStandardCapacity(void)
{
    // Version 2, byte addresses: sector 3 is byte 1536.
    CHECK(_setUp(EMU_SDSC_V2));
    CHECK(pifSd_Start(s_p));
    CHECK(s_p->_type == PIF_SDT_SDSC_V2);
    CHECK(s_p->_sectors == EMU_SECTORS);
    CHECK(s_emu_cmd_count[16] == 1);
    _fill(s_buf, PIF_SD_SECTOR_SIZE, 3);
    CHECK(pifSd_Write(s_p, 3, s_buf, 1));
    CHECK(!memcmp(s_emu_media[3], s_buf, PIF_SD_SECTOR_SIZE));

    // Version 1: CMD8 is illegal to it, no OCR.
    CHECK(_setUp(EMU_SDSC_V1));
    CHECK(pifSd_Start(s_p));
    CHECK(s_p->_type == PIF_SDT_SDSC_V1);
    CHECK(s_p->_ocr == 0 && s_emu_cmd_count[58] == 0);
    CHECK(pifSd_Read(s_p, 3, s_buf, 2));
    CHECK(!memcmp(s_buf, s_emu_media[3], 2 * PIF_SD_SECTOR_SIZE));
}

static void testNeverReady(void)
{
    CHECK(_setUp(EMU_SDHC));
    s_emu_acmd41_needed = -1;
    s_p->init_timeout = 50;
    CHECK(!pifSd_Start(s_p));
    CHECK(pif_error == E_TIMEOUT && s_p->_fail_step == PIF_SDS_ACMD41);
    CHECK(s_p->_type == PIF_SDT_NONE);
}

/**
 * A card that holds MISO low and never lets go, which is what one left part way through a program cycle does.
 * It has to be told apart from a card that is not there: R1_NONE (0xFF) against R1_BUSY (0xFE), E_CANNOT_FOUND
 * against E_TIMEOUT. The two call for opposite answers, so reporting them alike would send a caller the wrong
 * way, and the only place the difference survives is _fail_resp.
 */
static void testStuckCard(void)
{
    CHECK(_setUp(EMU_STUCK_BUSY));
    CHECK(!pifSd_Start(s_p));
    CHECK(s_p->_type == PIF_SDT_NONE && s_p->_fail_step == PIF_SDS_CMD0);
    CHECK(s_p->_fail_resp == 0xFE && pif_error == E_TIMEOUT);

    // Against the card that is simply not there, over the same step.
    CHECK(_setUp(EMU_NO_CARD));
    CHECK(!pifSd_Start(s_p));
    CHECK(s_p->_fail_step == PIF_SDS_CMD0);
    CHECK(s_p->_fail_resp == 0xFF && pif_error == E_CANNOT_FOUND);
}

static void testBadRequests(void)
{
    CHECK(_setUp(EMU_SDHC));
    CHECK(pifSd_Start(s_p));
    CHECK(!pifSd_Read(s_p, EMU_SECTORS, s_buf, 1) && pif_error == E_INVALID_PARAM);
    CHECK(!pifSd_Write(s_p, EMU_SECTORS - 1, s_buf, 2) && pif_error == E_INVALID_PARAM);
    CHECK(!pifSd_Read(s_p, 0, s_buf, 0) && pif_error == E_INVALID_PARAM);

    // A sector the card rejects; the card is still usable afterwards. _fail_resp has to carry the data
    // response the card gave, 0x0B here, because that byte is all a caller gets to tell a sector that
    // arrived damaged from one the card refuses outright.
    s_emu_reject_write = TRUE;
    CHECK(!pifSd_Write(s_p, 5, s_buf, 1));
    CHECK(pif_error == E_WRONG_DATA && s_p->_fail_step == PIF_SDS_WRITE);
    CHECK(s_p->_fail_resp == 0x0B);
    // The same of the multiple sector write, which answers a data response for each sector.
    CHECK(!pifSd_Write(s_p, 5, s_buf, 2));
    CHECK(pif_error == E_WRONG_DATA && s_p->_fail_step == PIF_SDS_WRITE && s_p->_fail_resp == 0x0B);
    s_emu_reject_write = FALSE;
    _fill(s_buf, PIF_SD_SECTOR_SIZE, 9);
    CHECK(pifSd_Write(s_p, 5, s_buf, 1));
    CHECK(!memcmp(s_emu_media[5], s_buf, PIF_SD_SECTOR_SIZE));
}

/**
 * The write that does not wait for the card. pifSd_StartWrite() sends one sector and comes back while the
 * card is still storing it, with the chip select high, so anything else on the same bus can have it
 * meanwhile. pifSd_IsBusy() is what says when the card is done, and costs one byte.
 */
static void testStartWrite(void)
{
    uint8_t expect[4 * PIF_SD_SECTOR_SIZE];
    BOOL busy = TRUE;
    int i, rounds;

    CHECK(_setUp(EMU_SDHC));
    CHECK(pifSd_Start(s_p));
    _fill(expect, sizeof(expect), 21);

    // The card is free before any of it starts, and still storing right after a sector goes out.
    CHECK(pifSd_IsBusy(s_p, &busy) && !busy);
    CHECK(pifSd_StartWrite(s_p, 300, expect));
    CHECK(pifSd_IsBusy(s_p, &busy) && busy);
    CHECK(!s_emu_cs);                                   // and the bus is free while the card stores it

    // A run of sectors is the same call again, each one asked for before it goes out.
    for (i = 1; i < 4; i++) {
        for (rounds = 0; rounds < 100; rounds++) {
            CHECK(pifSd_IsBusy(s_p, &busy));
            CHECK(!s_emu_cs);                           // asking leaves the bus as it found it
            if (!busy) break;
        }
        CHECK(!busy && rounds < 100);
        CHECK(pifSd_StartWrite(s_p, 300 + i, expect + i * PIF_SD_SECTOR_SIZE));
    }
    for (rounds = 0; rounds < 100; rounds++) {
        CHECK(pifSd_IsBusy(s_p, &busy));
        if (!busy) break;
    }
    CHECK(!busy && rounds < 100);
    CHECK(!memcmp(s_emu_media[300], expect, sizeof(expect)));
    CHECK(s_emu_cmd_count[24] == 4 && s_emu_cmd_count[25] == 0);

    // Nothing has to be seen over: the card takes any call again and reads back what it was given.
    CHECK(pifSd_Read(s_p, 300, s_buf, 4));
    CHECK(!memcmp(s_buf, expect, sizeof(expect)));
}

/**
 * A card that is still storing something from before. pifSd_StartWrite() does not stand waiting for it: the
 * command goes out with no wait at all, the card answers busy, and that comes back as E_INVALID_STATE with
 * nothing sent. This is the one place the call could have held the CPU for write_timeout.
 */
static void testStartWhileBusy(void)
{
    BOOL busy = FALSE;
    int rounds;

    CHECK(_setUp(EMU_SDHC));
    CHECK(pifSd_Start(s_p));
    _fill(s_buf, PIF_SD_SECTOR_SIZE, 99);

    s_emu_busy = 20;                                    // still storing something from before
    CHECK(pifSd_IsBusy(s_p, &busy) && busy);
    CHECK(!pifSd_StartWrite(s_p, 700, s_buf));
    CHECK(pif_error == E_INVALID_STATE && s_p->_fail_step == PIF_SDS_WRITE && s_p->_fail_resp == 0xFE);
    CHECK(s_emu_cmd_count[24] == 0);                    // nothing went out, and nothing was waited for
    CHECK(!s_emu_cs);
    CHECK(s_emu_busy > 0);                              // it really was still busy, not already free
    // The refusal is counted, with why: a client that falls back to the call which waits pays for it in the
    // time of its task, and this is where every one of them can be seen without the client counting its own.
    CHECK(s_p->_refused == 1);

    // Once the card is free the same call goes through.
    for (rounds = 0; rounds < 200; rounds++) {
        CHECK(pifSd_IsBusy(s_p, &busy));
        if (!busy) break;
    }
    CHECK(!busy && rounds < 200);
    CHECK(pifSd_StartWrite(s_p, 700, s_buf));
    CHECK(s_emu_cmd_count[24] == 1);
    CHECK(s_p->_refused == 1);                          // a sector that went through is not one of them

    // A call that holds the CPU waits the card out as it always does: there is nothing to see the write
    // over, and no state of this library to clear.
    CHECK(pifSd_Read(s_p, 0, s_buf + PIF_SD_SECTOR_SIZE, 1));
    CHECK(!memcmp(s_emu_media[700], s_buf, PIF_SD_SECTOR_SIZE));
}

// A bus module that offers nothing but the three calls that hold the CPU, as pif_sd_sdio does.
static BOOL _syncStart(PifSd *p_owner) { return TRUE; }
static BOOL _syncRead(PifSd *p_owner, uint32_t sector, uint8_t *p_data, uint32_t count) { return TRUE; }
static BOOL _syncWrite(PifSd *p_owner, uint32_t sector, const uint8_t *p_data, uint32_t count) { return TRUE; }
static BOOL _syncStartWrite(PifSd *p_owner, uint32_t sector, const uint8_t *p_data) { return TRUE; }

/**
 * What a bus module without the two calls that do not wait for the card answers, and what pifSd_Init() makes
 * of a start_write with no is_busy beside it.
 */
static void testWithoutPollPath(void)
{
    static const PifSdOps c_sync = { _syncStart, _syncRead, _syncWrite, NULL, NULL };
    static const PifSdOps c_noBusy = { _syncStart, _syncRead, _syncWrite, _syncStartWrite, NULL };
    PifSd sd;
    BOOL busy = TRUE;

    CHECK(pifSd_Init(&sd, PIF_ID_AUTO, PIF_SDB_SPI, &c_sync));
    sd._type = PIF_SDT_SDHC;
    sd._sectors = 16;
    CHECK(!pifSd_StartWrite(&sd, 0, s_buf) && pif_error == E_CANNOT_USE);
    CHECK(!pifSd_IsBusy(&sd, &busy) && pif_error == E_CANNOT_USE);

    // start_write with nothing to say when the card has stored the sector is refused outright.
    CHECK(!pifSd_Init(&sd, PIF_ID_AUTO, PIF_SDB_SPI, &c_noBusy) && pif_error == E_INVALID_PARAM);
}
/**
 * Something else on the same wires. The card is one device of a PifSpiPort, so while another device holds the
 * port every call of the card is refused instead of cutting into the conversation the other one is having. This
 * is what used to be true only because the tasks driving the two never ran inside one another.
 */
static void testBusHeldByAnother(void)
{
    uint8_t byte = 0xFF;
    BOOL busy = FALSE;

    CHECK(_setUp(EMU_SDHC));
    CHECK(pifSd_Start(s_p));
    _fill(s_buf, PIF_SD_SECTOR_SIZE, 55);

    // The other device opens a conversation of its own and keeps it open.
    CHECK(pifSpiDevice_Select(s_emu_other, TRUE));
    CHECK(pifSpiDevice_Transfer(s_emu_other, &byte, NULL, 1));

    CHECK(!pifSd_Read(s_p, 0, s_buf + PIF_SD_SECTOR_SIZE, 1) && pif_error == E_INVALID_STATE);
    CHECK(!pifSd_Write(s_p, 0, s_buf, 1) && pif_error == E_INVALID_STATE);
    CHECK(!pifSd_StartWrite(s_p, 0, s_buf) && pif_error == E_INVALID_STATE);
    CHECK(!pifSd_IsBusy(s_p, &busy) && pif_error == E_INVALID_STATE);
    CHECK(s_emu_cmd_count[17] == 0 && s_emu_cmd_count[24] == 0);	// not one of them reached the wire

    // And the card itself cannot be cut into either.
    CHECK(pifSd_StartWrite(s_p, 0, s_buf) == FALSE);

    // The other device lets go, and the card has the bus back.
    pifSpiDevice_Give(s_emu_other);
    CHECK(pifSd_Write(s_p, 500, s_buf, 1));
    CHECK(!memcmp(s_emu_media[500], s_buf, PIF_SD_SECTOR_SIZE));

    // Every refusal was counted, and the clock of the card was put back for it.
    CHECK(s_emu_port.error_count >= 4);
    CHECK(s_emu_hz == PIF_SD_SPI_HZ);
}

typedef struct
{
    const char *p_name;
    void (*run)(void);
} TestCase;

static const TestCase s_tests[] = {
    { "init parameters, no start", testInitParams },
    { "no card", testNoCard },
    { "SDHC start, one sector", testSdhc },
    { "multiple blocks", testMultiBlock },
    { "standard capacity v1, v2", testStandardCapacity },
    { "card never ready", testNeverReady },
    { "card stuck busy against no card", testStuckCard },
    { "bad requests, rejected write", testBadRequests },
    { "start a write, bus free while the card stores it", testStartWrite },
    { "starting while the card is still busy", testStartWhileBusy },
    { "a bus module that only waits", testWithoutPollPath },
    { "another device holding the bus", testBusHeldByAnother },
};

static BOOL _portSetup(void)
{
    return TRUE;
}

int main(void)
{
    int failed = 0;
    size_t t;

    if (!pif_Init(_timer1us, _portSetup, NULL)) {
        printf("pif_sd_spi: setup failed (%d)\n", pif_error);
        return 1;
    }

    printf("pif_sd_spi\n");
    for (t = 0; t < sizeof(s_tests) / sizeof(s_tests[0]); t++) {
        s_failed = FALSE;
        (*s_tests[t].run)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", s_tests[t].p_name);
        if (s_failed) failed++;
    }
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
