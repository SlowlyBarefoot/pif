// SPDX-License-Identifier: BSD-3-Clause
// PifRc522 against an MFRC522 in memory on a fake SPI port: detection and the setup a reset leaves
// behind, the CRC_A unit against the frames the standard writes out, REQA and WUPA, the anticollision
// loop over one card, two cards and a 7 byte UID that cascades, halting, and the MIFARE Classic
// commands including the value blocks. The detect task is run a poll at a time.
#include "rc522_emu.h"

#include "sensor/rfid/pif_rc522_spi.h"

#include <stdio.h>


// Works regardless of NDEBUG, and reports where the failure happened.
#define CHECK(COND) \
    do { \
        if (!(COND)) { \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #COND); \
            s_failed = TRUE; \
            return; \
        } \
    } while (0)

#define CHECK_EQ(GOT, EXP) \
    do { \
        if ((long)(GOT) != (long)(EXP)) { \
            printf("  FAIL %s:%d: %s is %ld, expected %ld\n", __FILE__, __LINE__, #GOT, \
                   (long)(GOT), (long)(EXP)); \
            s_failed = TRUE; \
            return; \
        } \
    } while (0)

static BOOL s_failed;
static PifRc522 s_rc522;
static uint32_t s_time_us;

static const uint8_t s_uid_a[4] = { 0xDE, 0xAD, 0xBE, 0xEF };
static const uint8_t s_uid_b[4] = { 0xDE, 0xAD, 0xBE, 0xEE };	// differs from A in one bit only
static const uint8_t s_uid_long[7] = { 0x04, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };

// What the detect task reported
static int s_detect_count, s_remove_count;
static PifRc522Uid s_detected;


static uint32_t _timer1us(void)
{
    return s_time_us;
}

static BOOL _portSetup(void)
{
    return pifTaskManager_Init(4, 0);
}

static void _evtDetect(PifRc522 *p_owner, PifRc522Uid *p_uid)
{
    (void)p_owner;
    s_detect_count++;
    s_detected = *p_uid;
}

static void _evtRemove(PifRc522 *p_owner)
{
    (void)p_owner;
    s_remove_count++;
}

static BOOL _setUp(void)
{
    if (!_emuInit()) return FALSE;
    s_detect_count = s_remove_count = 0;
    memset(&s_detected, 0, sizeof(s_detected));
    return pifRc522Spi_Init(&s_rc522, PIF_ID_AUTO, &s_emu_port, NULL, NULL);
}

// Runs the detect task once, whatever its period says.
static void _poll(void)
{
    pifTask_SetTrigger(s_rc522._p_task, 0);
    s_time_us += 1000;
    pifTaskManager_Loop();
}

static void _testInitParams(void)
{
    CHECK(_emuInit());
    CHECK(!pifRc522Spi_Init(NULL, PIF_ID_AUTO, &s_emu_port, NULL, NULL) && pif_error == E_INVALID_PARAM);
    CHECK(!pifRc522Spi_Init(&s_rc522, PIF_ID_AUTO, NULL, NULL, NULL) && pif_error == E_INVALID_PARAM);
    CHECK(!pifRc522Spi_Detect(NULL, NULL) && pif_error == E_INVALID_PARAM);
}

static void _testDetect(void)
{
    CHECK(_emuInit());
    CHECK(pifRc522Spi_Detect(&s_emu_port, NULL));

    // A board that is not there leaves the bus at one level or the other.
    s_emu_version = 0xFF;
    CHECK(!pifRc522Spi_Detect(&s_emu_port, NULL) && pif_error == E_CANNOT_FOUND);
    s_emu_version = 0x00;
    CHECK(!pifRc522Spi_Detect(&s_emu_port, NULL) && pif_error == E_CANNOT_FOUND);
}

static void _testConfigSetsTheChipUp(void)
{
    uint8_t value;
    PifRc522RxGain gain;

    CHECK(_setUp());
    CHECK_EQ(s_emu_resets, 1);

    // The timer on automatic with the 25ms run, 100% ASK, the CRC_A preset and the antenna on.
    CHECK(pifRc522_ReadReg(&s_rc522, RC522_REG_T_MODE, &value));
    CHECK_EQ(value, RC522_TM_AUTO_MASK);
    CHECK(pifRc522_ReadReg(&s_rc522, RC522_REG_T_PRESCALER, &value));
    CHECK_EQ(value, 169);
    CHECK(pifRc522_ReadReg(&s_rc522, RC522_REG_T_RELOAD_H, &value));
    CHECK_EQ(value, 1000 >> 8);
    CHECK(pifRc522_ReadReg(&s_rc522, RC522_REG_T_RELOAD_L, &value));
    CHECK_EQ(value, 1000 & 0xFF);
    CHECK(pifRc522_ReadReg(&s_rc522, RC522_REG_TX_ASK, &value));
    CHECK_EQ(value, RC522_TA_FORCE_100_ASK_MASK);
    CHECK(pifRc522_ReadReg(&s_rc522, RC522_REG_MODE, &value));
    CHECK_EQ(value & RC522_MODE_CRC_PRESET_MASK, RC522_MODE_CRC_PRESET_6363);
    CHECK(pifRc522_ReadReg(&s_rc522, RC522_REG_TX_CONTROL, &value));
    CHECK_EQ(value & RC522_TC_ANTENNA_MASK, RC522_TC_ANTENNA_MASK);

    CHECK(pifRc522_AntennaOff(&s_rc522));
    CHECK(pifRc522_ReadReg(&s_rc522, RC522_REG_TX_CONTROL, &value));
    CHECK_EQ(value & RC522_TC_ANTENNA_MASK, 0);
    CHECK(pifRc522_AntennaOn(&s_rc522));

    CHECK(pifRc522_SetAntennaGain(&s_rc522, RC522_RX_GAIN_48DB));
    CHECK(pifRc522_GetAntennaGain(&s_rc522, &gain));
    CHECK_EQ(gain, RC522_RX_GAIN_48DB);
    CHECK(!pifRc522_SetAntennaGain(&s_rc522, (PifRc522RxGain)0x08) && pif_error == E_INVALID_PARAM);

    CHECK(pifRc522_GetVersion(&s_rc522, &value));
    CHECK_EQ(value, 0x92);
}

static void _testSelfTest(void)
{
    uint8_t digest[PIF_RC522_FIFO_SIZE];
    uint8_t value;
    int i;

    CHECK(_setUp());
    CHECK(pifRc522_SelfTest(&s_rc522, digest));
    for (i = 0; i < PIF_RC522_FIFO_SIZE; i++) CHECK_EQ(digest[i], (uint8_t)(EMU_SELF_TEST_SEED + i));

    // It leaves the self test off and the chip set up again, so a card can be read right after.
    CHECK(pifRc522_ReadReg(&s_rc522, RC522_REG_AUTO_TEST, &value));
    CHECK_EQ(value, 0);
    CHECK(pifRc522_ReadReg(&s_rc522, RC522_REG_TX_CONTROL, &value));
    CHECK_EQ(value & RC522_TC_ANTENNA_MASK, RC522_TC_ANTENNA_MASK);
}

static void _testCrc(void)
{
    uint8_t frame[2], crc[2];

    CHECK(_setUp());

    // ISO/IEC 14443-3 writes the halt command out as 50 00 57 CD, the CRC_A low byte first.
    frame[0] = RC522_PICC_CMD_HLTA;
    frame[1] = 0x00;
    CHECK(pifRc522_CalculateCrc(&s_rc522, frame, 2, crc));
    CHECK_EQ(crc[0], 0x57);
    CHECK_EQ(crc[1], 0xCD);

    // And the request for an answer to select as E0 80 31 73.
    frame[0] = RC522_PICC_CMD_RATS;
    frame[1] = 0x80;
    CHECK(pifRc522_CalculateCrc(&s_rc522, frame, 2, crc));
    CHECK_EQ(crc[0], 0x31);
    CHECK_EQ(crc[1], 0x73);

    CHECK(!pifRc522_CalculateCrc(&s_rc522, frame, 0, crc) && pif_error == E_INVALID_PARAM);
}

static void _testNoCard(void)
{
    CHECK(_setUp());
    CHECK(!pifRc522_IsNewCardPresent(&s_rc522));
    CHECK_EQ(s_rc522._status, RC522_STATUS_TIMEOUT);
    CHECK_EQ(pif_error, E_TIMEOUT);
    CHECK(!pifRc522_ReadCardSerial(&s_rc522));
    CHECK_EQ(s_rc522._uid.size, 0);
}

static void _testOneCard(void)
{
    uint8_t atqa[2], size;

    CHECK(_setUp());
    _emuSetCard(0, s_uid_a, 4, 0x08);

    size = sizeof(atqa);
    CHECK(pifRc522_PiccRequestA(&s_rc522, atqa, &size));
    CHECK_EQ(size, 2);
    CHECK_EQ(atqa[0], 0x04);

    CHECK(pifRc522_ReadCardSerial(&s_rc522));
    CHECK_EQ(s_rc522._uid.size, 4);
    CHECK(!memcmp(s_rc522._uid.uid, s_uid_a, 4));
    CHECK_EQ(s_rc522._uid.sak, 0x08);
    CHECK_EQ(pifRc522_GetPiccType(s_rc522._uid.sak), RC522_PICC_TYPE_MIFARE_1K);

    // A short buffer is turned down before anything goes out on the air.
    size = 1;
    CHECK(!pifRc522_PiccRequestA(&s_rc522, atqa, &size));
    CHECK_EQ(s_rc522._status, RC522_STATUS_NO_ROOM);
}

static void _testHalt(void)
{
    CHECK(_setUp());
    _emuSetCard(0, s_uid_a, 4, 0x08);

    CHECK(pifRc522_IsNewCardPresent(&s_rc522));
    CHECK(pifRc522_ReadCardSerial(&s_rc522));
    CHECK(pifRc522_PiccHaltA(&s_rc522));

    // A halted card says nothing to REQA, and WUPA is what brings it back.
    CHECK(!pifRc522_IsNewCardPresent(&s_rc522));
    CHECK_EQ(s_rc522._status, RC522_STATUS_TIMEOUT);
    {
        uint8_t atqa[2], size = sizeof(atqa);

        CHECK(pifRc522_PiccWakeupA(&s_rc522, atqa, &size));
    }
    CHECK(pifRc522_ReadCardSerial(&s_rc522));
    CHECK(!memcmp(s_rc522._uid.uid, s_uid_a, 4));
}

static void _testCascadedUid(void)
{
    CHECK(_setUp());
    _emuSetCard(0, s_uid_long, 7, 0x00);

    CHECK(pifRc522_IsNewCardPresent(&s_rc522));
    CHECK(pifRc522_ReadCardSerial(&s_rc522));
    CHECK_EQ(s_rc522._uid.size, 7);
    CHECK(!memcmp(s_rc522._uid.uid, s_uid_long, 7));
    CHECK_EQ(s_rc522._uid.sak, 0x00);
    CHECK_EQ(pifRc522_GetPiccType(s_rc522._uid.sak), RC522_PICC_TYPE_MIFARE_UL);
}

static void _testTwoCards(void)
{
    CHECK(_setUp());
    _emuSetCard(0, s_uid_a, 4, 0x08);
    _emuSetCard(1, s_uid_b, 4, 0x08);

    // The loop runs into the collision in the last byte and takes the card whose bit is 1 there.
    CHECK(pifRc522_IsNewCardPresent(&s_rc522));
    CHECK(pifRc522_ReadCardSerial(&s_rc522));
    CHECK(!memcmp(s_rc522._uid.uid, s_uid_a, 4));

    // With that one halted, the other is the only one left to answer REQA.
    CHECK(pifRc522_PiccHaltA(&s_rc522));
    CHECK(pifRc522_IsNewCardPresent(&s_rc522));
    CHECK(pifRc522_ReadCardSerial(&s_rc522));
    CHECK(!memcmp(s_rc522._uid.uid, s_uid_b, 4));
}

static void _testMifareReadWrite(void)
{
    PifRc522Key key;
    uint8_t buffer[PIF_RC522_READ_SIZE];
    uint8_t data[PIF_RC522_BLOCK_SIZE];
    uint8_t size;
    int i;

    CHECK(_setUp());
    _emuSetCard(0, s_uid_a, 4, 0x08);
    CHECK(pifRc522_IsNewCardPresent(&s_rc522));
    CHECK(pifRc522_ReadCardSerial(&s_rc522));

    memset(key.key, 0xFF, sizeof(key.key));
    CHECK(pifRc522_MifareAuthenticate(&s_rc522, RC522_PICC_CMD_MF_AUTH_KEY_A, 4, &key, &s_rc522._uid));

    for (i = 0; i < PIF_RC522_BLOCK_SIZE; i++) data[i] = (uint8_t)(0x10 + i);
    CHECK(pifRc522_MifareWrite(&s_rc522, 4, data, sizeof(data)));
    CHECK(!memcmp(s_emu_media[4], data, sizeof(data)));

    size = sizeof(buffer);
    CHECK(pifRc522_MifareRead(&s_rc522, 4, buffer, &size));
    CHECK_EQ(size, PIF_RC522_READ_SIZE);
    CHECK(!memcmp(buffer, data, PIF_RC522_BLOCK_SIZE));

    // A block of another sector is not open, so the card turns the read down.
    size = sizeof(buffer);
    CHECK(!pifRc522_MifareRead(&s_rc522, 8, buffer, &size));
    CHECK_EQ(s_rc522._status, RC522_STATUS_MIFARE_NACK);

    // The cipher off means the sector is shut again.
    pifRc522_StopCrypto1(&s_rc522);
    CHECK_EQ(s_emu_auth_sector, -1);

    // A wrong key gets no answer at all, which is how a card turns one down.
    CHECK(pifRc522_PiccHaltA(&s_rc522));
    {
        uint8_t atqa[2], asize = sizeof(atqa);

        CHECK(pifRc522_PiccWakeupA(&s_rc522, atqa, &asize));
    }
    CHECK(pifRc522_ReadCardSerial(&s_rc522));
    memset(key.key, 0x11, sizeof(key.key));
    CHECK(!pifRc522_MifareAuthenticate(&s_rc522, RC522_PICC_CMD_MF_AUTH_KEY_A, 4, &key, &s_rc522._uid));
    CHECK_EQ(s_rc522._status, RC522_STATUS_TIMEOUT);

    CHECK(!pifRc522_MifareWrite(&s_rc522, 4, data, 4) && pif_error == E_INVALID_PARAM);
}

static void _testMifareValueBlock(void)
{
    PifRc522Key key;
    int32_t value;

    CHECK(_setUp());
    _emuSetCard(0, s_uid_a, 4, 0x08);
    CHECK(pifRc522_IsNewCardPresent(&s_rc522));
    CHECK(pifRc522_ReadCardSerial(&s_rc522));

    memset(key.key, 0xFF, sizeof(key.key));
    CHECK(pifRc522_MifareAuthenticate(&s_rc522, RC522_PICC_CMD_MF_AUTH_KEY_A, 4, &key, &s_rc522._uid));

    CHECK(pifRc522_MifareSetValue(&s_rc522, 5, 100));
    CHECK(pifRc522_MifareGetValue(&s_rc522, 5, &value));
    CHECK_EQ(value, 100);

    CHECK(pifRc522_MifareIncrement(&s_rc522, 5, 7));
    CHECK(pifRc522_MifareTransfer(&s_rc522, 5));
    CHECK(pifRc522_MifareGetValue(&s_rc522, 5, &value));
    CHECK_EQ(value, 107);

    CHECK(pifRc522_MifareDecrement(&s_rc522, 5, 50));
    CHECK(pifRc522_MifareTransfer(&s_rc522, 5));
    CHECK(pifRc522_MifareGetValue(&s_rc522, 5, &value));
    CHECK_EQ(value, 57);

    // A block that is not a value block does not read as a number.
    CHECK(pifRc522_MifareWrite(&s_rc522, 6, key.key, PIF_RC522_KEY_SIZE) == FALSE &&
            pif_error == E_INVALID_PARAM);
    CHECK(!pifRc522_MifareGetValue(&s_rc522, 6, &value));
    CHECK_EQ(s_rc522._status, RC522_STATUS_ERROR);
}

static void _testDetectTask(void)
{
    CHECK(_setUp());
    s_rc522.evt_detect = _evtDetect;
    s_rc522.evt_remove = _evtRemove;

    CHECK(!pifRc522_StartDetect(&s_rc522, 0) && pif_error == E_INVALID_PARAM);
    CHECK(pifRc522_StartDetect(&s_rc522, 100));

    // Nothing in the field: nothing is reported.
    _poll();
    CHECK_EQ(s_detect_count, 0);
    CHECK_EQ(s_remove_count, 0);

    _emuSetCard(0, s_uid_a, 4, 0x08);
    _poll();
    CHECK_EQ(s_detect_count, 1);
    CHECK_EQ(s_detected.size, 4);
    CHECK(!memcmp(s_detected.uid, s_uid_a, 4));

    // The same card lying still is kept, not reported again.
    _poll();
    _poll();
    CHECK_EQ(s_detect_count, 1);
    CHECK_EQ(s_remove_count, 0);

    // Another card takes its place.
    _emuSetCard(0, s_uid_b, 4, 0x08);
    _poll();
    CHECK_EQ(s_detect_count, 2);
    CHECK(!memcmp(s_detected.uid, s_uid_b, 4));

    // Gone: it takes detect_miss_count polls to say so.
    _emuSetCard(0, NULL, 0, 0);
    _poll();
    CHECK_EQ(s_remove_count, 0);
    _poll();
    CHECK_EQ(s_remove_count, 1);
    CHECK_EQ(s_rc522._uid.size, 0);

    pifRc522_StopDetect(&s_rc522);
    _emuSetCard(0, s_uid_a, 4, 0x08);
    pifTaskManager_Loop();
    CHECK_EQ(s_detect_count, 2);
}

static void _testPiccTypeNames(void)
{
    CHECK_EQ(pifRc522_GetPiccType(0x08), RC522_PICC_TYPE_MIFARE_1K);
    CHECK_EQ(pifRc522_GetPiccType(0x18), RC522_PICC_TYPE_MIFARE_4K);
    CHECK_EQ(pifRc522_GetPiccType(0x09), RC522_PICC_TYPE_MIFARE_MINI);
    CHECK_EQ(pifRc522_GetPiccType(0x00), RC522_PICC_TYPE_MIFARE_UL);
    CHECK_EQ(pifRc522_GetPiccType(0x20), RC522_PICC_TYPE_ISO_14443_4);
    CHECK_EQ(pifRc522_GetPiccType(0x04), RC522_PICC_TYPE_NOT_COMPLETE);
    CHECK_EQ(pifRc522_GetPiccType(0x0A), RC522_PICC_TYPE_UNKNOWN);
    // Bit 2 of the SAK says the UID goes on, whatever the rest of it holds.
    CHECK_EQ(pifRc522_GetPiccType(0x7F), RC522_PICC_TYPE_NOT_COMPLETE);
    CHECK(pifRc522_GetPiccTypeName(RC522_PICC_TYPE_MIFARE_1K) != NULL);
    CHECK(pifRc522_GetPiccTypeName((PifRc522PiccType)99) != NULL);
}

static const struct
{
    void (*run)(void);
    const char *p_name;
} s_tests[] = {
    { _testInitParams, "init parameters" },
    { _testDetect, "detect" },
    { _testConfigSetsTheChipUp, "config sets the chip up" },
    { _testSelfTest, "self test" },
    { _testCrc, "CRC_A" },
    { _testNoCard, "no card" },
    { _testOneCard, "one card" },
    { _testHalt, "halt" },
    { _testCascadedUid, "7 byte UID" },
    { _testTwoCards, "two cards" },
    { _testMifareReadWrite, "MIFARE read and write" },
    { _testMifareValueBlock, "MIFARE value block" },
    { _testDetectTask, "detect task" },
    { _testPiccTypeNames, "PICC types" },
};

int main(void)
{
    int failed = 0;
    size_t t;

    if (!pif_Init(_timer1us, _portSetup, NULL)) {
        printf("pif_rc522: setup failed (%d)\n", pif_error);
        return 1;
    }

    printf("pif_rc522\n");
    for (t = 0; t < sizeof(s_tests) / sizeof(s_tests[0]); t++) {
        s_failed = FALSE;
        (*s_tests[t].run)();
        // A test that gave up in the middle left its device and its task behind.
        pifRc522Spi_Clear(&s_rc522);
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", s_tests[t].p_name);
        if (s_failed) failed++;
    }
    pifSpiPort_Clear(&s_emu_port);
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
