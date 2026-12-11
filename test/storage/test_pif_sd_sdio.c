// SPDX-License-Identifier: BSD-3-Clause
// pif_sd_sdio on an SD card in SD mode in memory: the start-up of each card type and the order it sends its
// commands in, the address the card is given, the four-line bus and a card that will not take it, the clock the
// bus is set to, reads and writes, the ask that does not wait for the card, and the failures: no card, a card that never powers up, bad requests.
#include "storage/pif_sd_sdio.h"
#include "sdio_emu.h"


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
static PifSdSdio s_sd;
static PifSd *const s_p = &s_sd.parent;		// what a client of the card uses
static uint8_t s_buf[4 * PIF_SD_SECTOR_SIZE];


static uint32_t _timer1us(void)
{
    return 0;
}

static BOOL _setUp(EmuCardKind kind)
{
    _emuReset(kind);
    return pifSdSdio_Init(&s_sd, PIF_ID_AUTO, _emuCommand, _emuRead, _emuWrite, _emuSetBus);
}

static void _fill(uint8_t *p_data, size_t size, uint8_t seed)
{
    size_t i;

    for (i = 0; i < size; i++) p_data[i] = (uint8_t)(seed + i * 13);
}

static void testInitParams(void)
{
    CHECK(!pifSdSdio_Init(&s_sd, PIF_ID_AUTO, NULL, _emuRead, _emuWrite, _emuSetBus) &&
            pif_error == E_INVALID_PARAM);
    CHECK(!pifSdSdio_Init(&s_sd, PIF_ID_AUTO, _emuCommand, NULL, _emuWrite, _emuSetBus) &&
            pif_error == E_INVALID_PARAM);
    CHECK(!pifSdSdio_Init(&s_sd, PIF_ID_AUTO, _emuCommand, _emuRead, NULL, _emuSetBus) &&
            pif_error == E_INVALID_PARAM);
    CHECK(_setUp(EMU_SDHC));
    CHECK(s_p->_type == PIF_SDT_NONE && s_p->_bus == PIF_SDB_SDIO);
    CHECK(s_sd.clock_hz == PIF_SD_SDIO_FULL_CLOCK && s_sd.use_4bit);
    // Nothing before a start.
    CHECK(!pifSd_Read(s_p, 0, s_buf, 1) && pif_error == E_INVALID_STATE);
}

static void testNoCard(void)
{
    CHECK(_setUp(EMU_NO_CARD));
    CHECK(!pifSd_Start(s_p));
    // CMD0 is answered by nothing, so an empty slot is only found when ACMD41 stays silent.
    CHECK(pif_error == E_CANNOT_FOUND);
    CHECK(s_p->_fail_step == PIF_SDS_ACMD41 && s_p->_type == PIF_SDT_NONE);
}

static void testSdhc(void)
{
    CHECK(_setUp(EMU_SDHC));
    CHECK(pifSd_Start(s_p));
    CHECK(s_p->_type == PIF_SDT_SDHC);
    CHECK(s_p->_sectors == EMU_SECTORS);
    CHECK(s_p->_ocr & (1UL << 30));
    CHECK(s_p->_fail_step == PIF_SDS_NONE);

    // The whole identification, in order, and no block length on a high capacity card.
    CHECK(s_emu_cmd_count[0] == 1 && s_emu_cmd_count[8] == 1);
    CHECK(s_emu_acmd_count[41] == 3 && s_emu_cmd_count[55] == 4);	// the three of ACMD41 and the one of ACMD6
    CHECK(s_emu_cmd_count[2] == 1 && s_emu_cmd_count[3] == 1 && s_emu_cmd_count[9] == 1);
    CHECK(s_emu_cmd_count[7] == 1 && s_emu_cmd_count[16] == 0);

    // The address the card published is the one it is spoken to by.
    CHECK(s_p->_rca == EMU_RCA);

    // Four lines, and the full clock once it is identified.
    CHECK(s_emu_acmd_count[6] == 1 && s_p->_bus_width == 4);
    CHECK(s_emu_width == 4 && s_emu_clock_hz == PIF_SD_SDIO_FULL_CLOCK);

    _fill(s_buf, PIF_SD_SECTOR_SIZE, 1);
    CHECK(pifSd_Write(s_p, 100, s_buf, 1));
    CHECK(!memcmp(s_emu_media[100], s_buf, PIF_SD_SECTOR_SIZE));
    memset(s_buf, 0, sizeof(s_buf));
    CHECK(pifSd_Read(s_p, 100, s_buf, 1));
    CHECK(s_buf[1] == (uint8_t)(1 + 13) && s_buf[511] == (uint8_t)(1 + 511 * 13));
}

static void testStartClock(void)
{
    // The start-up runs at 400kHz on one line, whatever the bus ends up at.
    CHECK(_setUp(EMU_SDHC));
    s_sd.clock_hz = 12000000;
    CHECK(pifSd_Start(s_p));
    CHECK(s_emu_clock_hz == 12000000 && s_emu_width == 4);

    // One line when the board asks for it: the card is never sent ACMD6.
    CHECK(_setUp(EMU_SDHC));
    s_sd.use_4bit = FALSE;
    CHECK(pifSd_Start(s_p));
    CHECK(s_emu_acmd_count[6] == 0 && s_p->_bus_width == 1 && s_emu_width == 1);
}

static void testRefused4Bit(void)
{
    // A card that will not take four lines is left on one, and the start-up still succeeds.
    CHECK(_setUp(EMU_SDHC));
    s_emu_refuse_4bit = TRUE;
    CHECK(pifSd_Start(s_p));
    CHECK(s_p->_type == PIF_SDT_SDHC);
    CHECK(s_p->_bus_width == 1 && s_emu_width == 1);
    CHECK(pifSd_Read(s_p, 0, s_buf, 1));
}

static void testMultiBlock(void)
{
    uint8_t expect[4 * PIF_SD_SECTOR_SIZE];

    CHECK(_setUp(EMU_SDHC));
    CHECK(pifSd_Start(s_p));
    _fill(expect, sizeof(expect), 7);
    CHECK(pifSd_Write(s_p, 200, expect, 4));
    CHECK(!memcmp(s_emu_media[200], expect, sizeof(expect)));

    memset(s_buf, 0, sizeof(s_buf));
    CHECK(pifSd_Read(s_p, 200, s_buf, 4));
    CHECK(!memcmp(s_buf, expect, sizeof(expect)));
}

static void testStandardCapacity(void)
{
    // Version 2: CMD8 is answered, and a standard capacity card is told its block length.
    CHECK(_setUp(EMU_SDSC_V2));
    CHECK(pifSd_Start(s_p));
    CHECK(s_p->_type == PIF_SDT_SDSC_V2);
    CHECK(s_p->_sectors == EMU_SECTORS);
    CHECK(s_emu_cmd_count[16] == 1);
    // Byte addresses, which is what the port is handed through pifSd_Address().
    CHECK(pifSd_Address(s_p, 3) == 3 * PIF_SD_SECTOR_SIZE);
    _fill(s_buf, PIF_SD_SECTOR_SIZE, 3);
    CHECK(pifSd_Write(s_p, 3, s_buf, 1));
    CHECK(!memcmp(s_emu_media[3], s_buf, PIF_SD_SECTOR_SIZE));

    // Version 1: CMD8 goes unanswered, and ACMD41 is sent without the high capacity bit.
    CHECK(_setUp(EMU_SDSC_V1));
    CHECK(pifSd_Start(s_p));
    CHECK(s_p->_type == PIF_SDT_SDSC_V1);
    CHECK(s_p->_sectors == EMU_SECTORS);
    CHECK(s_emu_cmd_count[16] == 1);
    CHECK(pifSd_Read(s_p, 3, s_buf, 2));
    CHECK(!memcmp(s_buf, s_emu_media[3], 2 * PIF_SD_SECTOR_SIZE));

    // A high capacity card addresses sectors.
    CHECK(_setUp(EMU_SDHC));
    CHECK(pifSd_Start(s_p));
    CHECK(pifSd_Address(s_p, 3) == 3);
}

static void testNeverReady(void)
{
    CHECK(_setUp(EMU_SDHC));
    s_emu_acmd41_needed = -1;
    s_p->init_timeout = 50;
    CHECK(!pifSd_Start(s_p));
    // It answered, it just never powered up, which is not the same as an empty slot.
    CHECK(pif_error == E_TIMEOUT && s_p->_fail_step == PIF_SDS_ACMD41);
    CHECK(s_p->_type == PIF_SDT_NONE);
}

static void testBadRequests(void)
{
    CHECK(_setUp(EMU_SDHC));
    CHECK(pifSd_Start(s_p));
    CHECK(!pifSd_Read(s_p, EMU_SECTORS, s_buf, 1) && pif_error == E_INVALID_PARAM);
    CHECK(!pifSd_Write(s_p, EMU_SECTORS - 1, s_buf, 2) && pif_error == E_INVALID_PARAM);
    CHECK(!pifSd_Read(s_p, 0, s_buf, 0) && pif_error == E_INVALID_PARAM);

    // A transfer the data path failed: the error of the port is kept and the card status read out.
    s_emu_fail_write = TRUE;
    CHECK(!pifSd_Write(s_p, 5, s_buf, 1));
    CHECK(pif_error == E_WRONG_DATA && s_p->_fail_step == PIF_SDS_WRITE);
    CHECK(s_emu_cmd_count[13] == 1);				// CMD13 asked the card what it made of it
    s_emu_fail_write = FALSE;

    s_emu_fail_read = TRUE;
    CHECK(!pifSd_Read(s_p, 5, s_buf, 1));
    CHECK(pif_error == E_TIMEOUT && s_p->_fail_step == PIF_SDS_READ);
    s_emu_fail_read = FALSE;

    // The error reported is the one of the transfer, not of the CMD13 that went to ask about it.
    s_emu_fail_write = TRUE;
    s_emu_fail_status = TRUE;
    CHECK(!pifSd_Write(s_p, 5, s_buf, 1));
    CHECK(pif_error == E_WRONG_DATA && s_p->_fail_step == PIF_SDS_WRITE);
    s_emu_fail_write = FALSE;
    s_emu_fail_status = FALSE;

    // Still usable afterwards.
    _fill(s_buf, PIF_SD_SECTOR_SIZE, 9);
    CHECK(pifSd_Write(s_p, 5, s_buf, 1));
    CHECK(!memcmp(s_emu_media[5], s_buf, PIF_SD_SECTOR_SIZE));
}

static void testNoSetBus(void)
{
    // A port that keeps the bus where it is: the card is left on one line and nothing else changes.
    _emuReset(EMU_SDHC);
    CHECK(pifSdSdio_Init(&s_sd, PIF_ID_AUTO, _emuCommand, _emuRead, _emuWrite, NULL));
    CHECK(pifSd_Start(s_p));
    CHECK(s_p->_type == PIF_SDT_SDHC && s_p->_bus_width == 1);
    CHECK(s_emu_acmd_count[6] == 0 && s_emu_clock_hz == 0);
    CHECK(pifSd_Read(s_p, 0, s_buf, 1));
}

/**
 * pifSd_IsBusy(). In SD mode it is CMD13 and the CURRENT_STATE of what comes back, which costs one command
 * and its answer: no data path, and no waiting for the card. There is no pifSd_StartWrite() to go with it
 * here, because act_write does not come back until the card has stored the sectors, so right after a write
 * the card is free; what this catches is a card that went off programming on its own.
 */
static void testIsBusy(void)
{
    BOOL busy = TRUE;
    int before;

    CHECK(_setUp(EMU_SDHC));
    CHECK(pifSd_Start(s_p));

    // A card in the transfer state is free, and asking costs exactly one CMD13.
    before = s_emu_cmd_count[13];
    CHECK(pifSd_IsBusy(s_p, &busy) && !busy);
    CHECK(s_emu_cmd_count[13] == before + 1);

    // One that is storing something says so, and goes on saying it rather than being waited out.
    s_emu_busy = 3;
    CHECK(pifSd_IsBusy(s_p, &busy) && busy);
    CHECK(pifSd_IsBusy(s_p, &busy) && busy);
    CHECK(pifSd_IsBusy(s_p, &busy) && busy);
    CHECK(pifSd_IsBusy(s_p, &busy) && !busy);

    // pifSd_Write() leaves the card free, which is what its act_write waits for.
    _fill(s_buf, PIF_SD_SECTOR_SIZE, 44);
    CHECK(pifSd_Write(s_p, 7, s_buf, 1));
    CHECK(pifSd_IsBusy(s_p, &busy) && !busy);

    // A card that will not answer CMD13 is a failed ask, not an answer of "free".
    s_emu_fail_status = TRUE;
    busy = TRUE;
    CHECK(!pifSd_IsBusy(s_p, &busy) && pif_error == E_TIMEOUT);
    s_emu_fail_status = FALSE;

    // Without a started card there is nothing to ask.
    CHECK(_setUp(EMU_SDHC));
    CHECK(!pifSd_IsBusy(s_p, &busy) && pif_error == E_INVALID_STATE);
}
/**
 * pifSd_StartWrite() in SD mode. It rests on the port: only one that waits for the card before each transfer
 * rather than after it can hand a sector over and come back, and write_no_wait is how it says so. Without
 * that there is nothing to offer and the call says E_CANNOT_USE rather than quietly wait.
 */
static void testStartWrite(void)
{
    uint8_t expect[PIF_SD_SECTOR_SIZE];
    BOOL busy = TRUE;
    int rounds;

    // A port that waits inside act_write, which is the default: the card is free when a write comes back,
    // and there is no sector to leave with it.
    CHECK(_setUp(EMU_SDHC));
    CHECK(pifSd_Start(s_p));
    _fill(expect, sizeof(expect), 66);
    CHECK(pifSd_Write(s_p, 9, expect, 1));
    CHECK(pifSd_IsBusy(s_p, &busy) && !busy);
    CHECK(!pifSd_StartWrite(s_p, 10, expect) && pif_error == E_CANNOT_USE);

    // A port that waits before the transfer instead. Its act_write leaves the card storing the last sector.
    CHECK(_setUp(EMU_SDHC));
    s_sd.write_no_wait = TRUE;
    s_emu_busy_after = 3;
    CHECK(pifSd_Start(s_p));

    CHECK(pifSd_StartWrite(s_p, 11, expect));
    CHECK(!memcmp(s_emu_media[11], expect, sizeof(expect)));
    CHECK(pifSd_IsBusy(s_p, &busy) && busy);            // still storing it

    // A second sector is refused while the first is being stored, rather than waited for.
    CHECK(!pifSd_StartWrite(s_p, 12, expect));
    CHECK(pif_error == E_INVALID_STATE && s_p->_fail_step == PIF_SDS_WRITE);
    CHECK(s_emu_cmd_count[24] == 0 && s_emu_cmd_count[25] == 0);     // the emulator sends no command of its own

    for (rounds = 0; rounds < 100; rounds++) {
        CHECK(pifSd_IsBusy(s_p, &busy));
        if (!busy) break;
    }
    CHECK(!busy && rounds < 100);
    CHECK(pifSd_StartWrite(s_p, 12, expect));
    CHECK(!memcmp(s_emu_media[12], expect, sizeof(expect)));

    // pifSd_Write() still promises the card has stored them when it returns: the wait act_write gave up is
    // done here instead, so it comes back with the card free.
    _fill(expect, sizeof(expect), 77);
    CHECK(pifSd_Write(s_p, 13, expect, 1));
    CHECK(pifSd_IsBusy(s_p, &busy) && !busy);
    CHECK(!memcmp(s_emu_media[13], expect, sizeof(expect)));

    // And a card that never finishes storing ends that wait at write_timeout rather than standing in it.
    s_p->write_timeout = 5;
    s_emu_busy_after = 0x7FFFFFF;
    CHECK(!pifSd_Write(s_p, 14, expect, 1));
    CHECK(pif_error == E_TIMEOUT && s_p->_fail_step == PIF_SDS_WRITE);
    s_emu_busy_after = 0;
}
typedef struct
{
    const char *p_name;
    void (*run)(void);
} TestCase;

static const TestCase s_tests[] = {
    { "init parameters, no start", testInitParams },
    { "no card", testNoCard },
    { "SDHC start, command order, four lines", testSdhc },
    { "start clock and the clock asked for", testStartClock },
    { "card that refuses four lines", testRefused4Bit },
    { "several sectors", testMultiBlock },
    { "standard capacity v1, v2, addressing", testStandardCapacity },
    { "card never powers up", testNeverReady },
    { "bad requests, failed transfers", testBadRequests },
    { "port without act_set_bus", testNoSetBus },
    { "is the card still storing", testIsBusy },
    { "a sector left with the card", testStartWrite },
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
        printf("pif_sd_sdio: setup failed (%d)\n", pif_error);
        return 1;
    }

    printf("pif_sd_sdio\n");
    for (t = 0; t < sizeof(s_tests) / sizeof(s_tests[0]); t++) {
        s_failed = FALSE;
        (*s_tests[t].run)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", s_tests[t].p_name);
        if (s_failed) failed++;
    }
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
