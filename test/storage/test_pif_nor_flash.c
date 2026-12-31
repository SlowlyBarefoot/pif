// SPDX-License-Identifier: BSD-3-Clause
// pif_nor_flash over an SPI NOR flash in memory: detection, programs cut at the page boundaries, erases waited for
// and left alone.
#include "storage/pif_nor_flash.h"
#include "nor_flash_emu.h"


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
static PifNorFlash s_flash;


static uint32_t _timer1us(void)
{
    return 0;
}

static BOOL _setUp(void)
{
    // A failed test returns early, so free what it left behind.
    pifNorFlash_Clear(&s_flash);
    if (!_emuInit()) return FALSE;
    s_emu_jedec[0] = 0xEF;
    s_emu_jedec[1] = 0x40;
    s_emu_jedec[2] = 0x12;
    s_emu_busy_reads = 2;
    return pifNorFlash_Init(&s_flash, PIF_ID_AUTO, &s_emu_port, NULL, 0);
}

static void _fill(uint8_t* p_data, size_t size, uint8_t seed)
{
    size_t i;

    for (i = 0; i < size; i++) p_data[i] = (uint8_t)(seed + i * 7);
}

static void testInit(void)
{
    CHECK(_setUp());
    CHECK(s_flash._capacity == EMU_CAPACITY);
    CHECK(s_flash._jedec_id[0] == 0xEF && s_flash._jedec_id[1] == 0x40 && s_flash._jedec_id[2] == 0x12);

    // Given, the capacity is taken as it is, up to what three address bytes reach.
    pifNorFlash_Clear(&s_flash);
    CHECK(pifNorFlash_Init(&s_flash, PIF_ID_AUTO, &s_emu_port, NULL, 0x8000));
    CHECK(s_flash._capacity == 0x8000);
    pifNorFlash_Clear(&s_flash);
    s_emu_jedec[2] = 0x19;
    CHECK(pifNorFlash_Init(&s_flash, PIF_ID_AUTO, &s_emu_port, NULL, 0));
    // 32MB, which is cut to what the address bytes reach unless the extended address register carries the rest.
    CHECK(s_flash._capacity == (0x2000000UL > PIF_NOR_FLASH_MAX_CAPACITY ? PIF_NOR_FLASH_MAX_CAPACITY : 0x2000000UL));

    // An ID that does not give the capacity as a power of two needs it given.
    pifNorFlash_Clear(&s_flash);
    s_emu_jedec[2] = 0x05;
    CHECK(!pifNorFlash_Init(&s_flash, PIF_ID_AUTO, &s_emu_port, NULL, 0) && pif_error == E_WRONG_DATA);
    CHECK(s_flash._p_device == NULL);

    // Nothing on the bus.
    memset(s_emu_jedec, 0xFF, sizeof(s_emu_jedec));
    CHECK(!pifNorFlash_Init(&s_flash, PIF_ID_AUTO, &s_emu_port, NULL, 0) && pif_error == E_CANNOT_FOUND);
    memset(s_emu_jedec, 0x00, sizeof(s_emu_jedec));
    CHECK(!pifNorFlash_Init(&s_flash, PIF_ID_AUTO, &s_emu_port, NULL, 0) && pif_error == E_CANNOT_FOUND);
}

static void testClear(void)
{
    PifSpiDevice *p_device;

    CHECK(_setUp());
    p_device = &s_flash._p_device->parent;
    CHECK(p_device != NULL && p_device->_p_port == &s_emu_port);

    // A transfer of the flash holding the port: the device cannot be taken off under it, and nothing of the
    // instance is undone, so the call can be made again.
    CHECK(pifSpiDevice_Take(p_device));
    CHECK(!pifNorFlash_Clear(&s_flash) && pif_error == E_INVALID_STATE);
    CHECK(s_flash._p_device == pifSpiDevice_Reg(p_device));

    pifSpiDevice_Give(p_device);
    CHECK(pifNorFlash_Clear(&s_flash));
    CHECK(s_flash._p_device == NULL);
    // The slot is free again, and asking a second time changes nothing.
    CHECK(pifSpiPort_AddDevice(&s_emu_port, PIF_ID_AUTO, 0, SDT_REG, NULL));
    CHECK(pifNorFlash_Clear(&s_flash));
}

static void testProgramRead(void)
{
    uint8_t data[600], read[600];

    CHECK(_setUp());
    _fill(data, sizeof(data), 0x11);

    // From the middle of a page into the fourth: 56, 256, 256 and 32 bytes.
    CHECK(pifNorFlash_Program(&s_flash, 200, data, sizeof(data)));
    CHECK(s_emu_program_count == 4 && !s_emu_crossed_page && !s_emu_ignored);
    CHECK(memcmp(s_emu_media + 200, data, sizeof(data)) == 0);
    CHECK(s_emu_media[199] == 0xFF && s_emu_media[800] == 0xFF);

    memset(read, 0, sizeof(read));
    CHECK(pifNorFlash_Read(&s_flash, 200, read, sizeof(read)));
    CHECK(memcmp(read, data, sizeof(data)) == 0);

    // A port that takes less than a page gets programs of its size, each with its own write enable.
    s_emu_program_count = 0;
    s_flash._p_device->reg.max_transfer_size = 64;
    CHECK(pifNorFlash_Program(&s_flash, 0x1000, data, 256));
    CHECK(s_emu_program_count == 4 && !s_emu_crossed_page && !s_emu_ignored);
    CHECK(memcmp(s_emu_media + 0x1000, data, 256) == 0);
    memset(read, 0, sizeof(read));
    CHECK(pifNorFlash_Read(&s_flash, 0x1000, read, 256));
    CHECK(memcmp(read, data, 256) == 0);

    // Nothing past the end.
    CHECK(!pifNorFlash_Program(&s_flash, EMU_CAPACITY - 4, data, 8) && pif_error == E_INVALID_PARAM);
    CHECK(!pifNorFlash_Read(&s_flash, EMU_CAPACITY, read, 1) && pif_error == E_INVALID_PARAM);
    CHECK(pifNorFlash_Read(&s_flash, EMU_CAPACITY - 1, read, 1));
}

static void testEraseSector(void)
{
    uint8_t data[64];

    CHECK(_setUp());
    _fill(data, sizeof(data), 0x22);
    CHECK(pifNorFlash_Program(&s_flash, 0x0FE0, data, sizeof(data)));

    // Any address in the sector erases the whole of it and nothing else.
    CHECK(pifNorFlash_EraseSector(&s_flash, 0x0123));
    CHECK(s_emu_erase_count == 1 && !s_emu_ignored);
    CHECK(s_emu_media[0x0FE0] == 0xFF && s_emu_media[0x0FFF] == 0xFF);
    CHECK(memcmp(s_emu_media + 0x1000, data + 0x20, 0x20) == 0);

    // Programmed again after the erase, it holds the new bytes.
    CHECK(pifNorFlash_Program(&s_flash, 0x0FE0, data, 0x20));
    CHECK(memcmp(s_emu_media + 0x0FE0, data, 0x20) == 0);
}

static void testEraseBlock(void)
{
    uint8_t data[32];

    CHECK(_setUp());
    _fill(data, sizeof(data), 0x55);

    // A 32KB block clears its eight sectors and stops at the top of them.
    CHECK(pifNorFlash_Program(&s_flash, 0x7FE0, data, sizeof(data)));
    CHECK(pifNorFlash_Program(&s_flash, 0x8000, data, sizeof(data)));
    CHECK(pifNorFlash_Erase(&s_flash, 0x1234, NFU_BLOCK_32KB));
    CHECK(s_emu_erase_count == 1 && s_emu_erase_size == EMU_HALF_BLOCK && !s_emu_ignored);
    CHECK(s_emu_media[0x7FE0] == 0xFF && s_emu_media[0x7FFF] == 0xFF);
    CHECK(!memcmp(s_emu_media + 0x8000, data, sizeof(data)));

    // A 64KB block clears the whole of the one the address falls in and nothing of the one below it.
    CHECK(pifNorFlash_Program(&s_flash, 0x1FFE0, data, sizeof(data)));
    CHECK(pifNorFlash_Program(&s_flash, 0x20000, data, sizeof(data)));
    CHECK(pifNorFlash_Erase(&s_flash, 0x1A000, NFU_BLOCK_64KB));
    CHECK(s_emu_erase_count == 2 && s_emu_erase_size == EMU_BLOCK && !s_emu_ignored);
    CHECK(s_emu_media[0x10000] == 0xFF && s_emu_media[0x1FFE0] == 0xFF && s_emu_media[0x1FFFF] == 0xFF);
    CHECK(!memcmp(s_emu_media + 0x8000, data, sizeof(data)));
    CHECK(!memcmp(s_emu_media + 0x20000, data, sizeof(data)));

    // Programmed again after the erase, the block holds the new bytes.
    CHECK(pifNorFlash_Program(&s_flash, 0x1FFE0, data, sizeof(data)));
    CHECK(!memcmp(s_emu_media + 0x1FFE0, data, sizeof(data)));

    // A unit that is not one of the three, and an address past the end: nothing goes out for either.
    s_emu_erase_count = 0;
    CHECK(!pifNorFlash_Erase(&s_flash, 0, (PifNorFlashUnit)99) && pif_error == E_INVALID_PARAM);
    CHECK(!pifNorFlash_Erase(&s_flash, EMU_CAPACITY, NFU_BLOCK_64KB) && pif_error == E_INVALID_PARAM);
    CHECK(s_emu_erase_count == 0 && !s_emu_ignored);
}

static void testEraseBlockLeftAlone(void)
{
    uint8_t read[4];
    BOOL busy;

    CHECK(_setUp());
    s_emu_busy_reads = 3;
    CHECK(pifNorFlash_StartErase(&s_flash, 0x11000, NFU_BLOCK_64KB));

    // A block erase is left alone exactly as a sector erase is.
    CHECK(!pifNorFlash_Read(&s_flash, 0, read, sizeof(read)) && pif_error == E_INVALID_STATE);
    CHECK(!pifNorFlash_StartErase(&s_flash, 0, NFU_SECTOR_4KB) && pif_error == E_INVALID_STATE);
    CHECK(!s_emu_ignored);

    do {
        CHECK(pifNorFlash_CheckBusy(&s_flash, &busy));
    } while (busy);
    CHECK(s_emu_erase_count == 1 && s_emu_erase_size == EMU_BLOCK);
    CHECK(pifNorFlash_Read(&s_flash, 0x11000, read, sizeof(read)));
}

// The command a read goes out with, and that the dummy bytes of a fast read are not mistaken for data -- which
// is what a read split on max_transfer_size would do if each piece did not carry them again.
static void testReadCommand(void)
{
    uint8_t data[300], read[300];

    CHECK(_setUp());
    _fill(data, sizeof(data), 0x33);
    CHECK(pifNorFlash_Program(&s_flash, 0x2000, data, sizeof(data)));

    memset(read, 0, sizeof(read));
    CHECK(pifNorFlash_Read(&s_flash, 0x2000, read, sizeof(read)));
    CHECK(!memcmp(read, data, sizeof(data)));
#ifdef PIF_USE_NOR_FLASH_FAST_READ
    CHECK(s_emu_cmd == 0x0B);
#else
    CHECK(s_emu_cmd == 0x03);
#endif

    // In pieces, from an address that is not aligned to one: every piece sends its own address and its own
    // dummy bytes behind it, so the bytes line up the same way.
    s_flash._p_device->reg.max_transfer_size = 64;
    memset(read, 0, sizeof(read));
    CHECK(pifNorFlash_Read(&s_flash, 0x2001, read, 200));
    CHECK(!memcmp(read, data + 1, 200));
    CHECK(!s_emu_ignored);
}

static void testEraseLeftAlone(void)
{
    uint8_t read[4];
    BOOL busy;
    int polls;

    CHECK(_setUp());
    s_emu_busy_reads = 4;
    CHECK(pifNorFlash_StartEraseSector(&s_flash, 0x2000));

    // Everything else waits for it, without touching the media.
    CHECK(!pifNorFlash_Read(&s_flash, 0, read, sizeof(read)) && pif_error == E_INVALID_STATE);
    CHECK(!pifNorFlash_Program(&s_flash, 0, read, sizeof(read)) && pif_error == E_INVALID_STATE);
    CHECK(!pifNorFlash_StartEraseChip(&s_flash) && pif_error == E_INVALID_STATE);
    CHECK(!s_emu_ignored);

    for (polls = 0; polls < 10; polls++) {
        CHECK(pifNorFlash_CheckBusy(&s_flash, &busy));
        if (!busy) break;
    }
    // Three of its four busy reads went to the refused calls above.
    CHECK(polls == 1);
    CHECK(pifNorFlash_Read(&s_flash, 0, read, sizeof(read)));

    // The whole device, the same way.
    CHECK(pifNorFlash_Program(&s_flash, 0x8000, read, sizeof(read)));
    s_emu_media[0x8000] = 0x00;
    CHECK(pifNorFlash_StartEraseChip(&s_flash));
    do {
        CHECK(pifNorFlash_CheckBusy(&s_flash, &busy));
    } while (busy);
    CHECK(s_emu_media[0x8000] == 0xFF && !s_emu_ignored);
}

#ifdef PIF_USE_NOR_FLASH_EXTENDED_ADDRESS

// A device of 32MB, which is two banks.
static BOOL _setUpBig(void)
{
    pifNorFlash_Clear(&s_flash);
    if (!_emuInit()) return FALSE;
    s_emu_jedec[0] = 0xEF;
    s_emu_jedec[1] = 0x40;
    s_emu_jedec[2] = 0x19;
    s_emu_busy_reads = 2;
    return pifNorFlash_Init(&s_flash, PIF_ID_AUTO, &s_emu_port, NULL, 0);
}

static void testExtendedAddress(void)
{
    uint8_t data[32], read[32];
    size_t i;

    CHECK(_setUpBig());
    CHECK(s_flash._capacity == 0x2000000UL);
    // The register is written once at the start, because a reset of the MCU alone leaves it as it was.
    CHECK(s_emu_ear == 0 && s_emu_ear_writes == 1);

    // Above 16MB the register names the bank and the command carries the rest of the address.
    _fill(data, sizeof(data), 0x40);
    CHECK(pifNorFlash_Program(&s_flash, 0x01002000, data, sizeof(data)));
    CHECK(s_emu_ear == 1 && s_emu_ear_writes == 2 && s_emu_last_addr == 0x01002000);
    memset(read, 0, sizeof(read));
    CHECK(pifNorFlash_Read(&s_flash, 0x01002000, read, sizeof(read)));
    CHECK(!memcmp(data, read, sizeof(data)) && s_emu_last_addr == 0x01002000);
    // The bank is in the register already, so nothing more goes to it.
    CHECK(s_emu_ear_writes == 2);

    // An erase names its bank the same way, and the write enable of the register does not take the one the
    // erase needs.
    CHECK(pifNorFlash_EraseSector(&s_flash, 0x01003000));
    CHECK(s_emu_ear == 1 && s_emu_last_addr == 0x01003000 && !s_emu_ignored);

    // Below 16MB again, which is bank 0.
    CHECK(pifNorFlash_Read(&s_flash, 0x2000, read, sizeof(read)));
    CHECK(s_emu_ear == 0 && s_emu_ear_writes == 3 && s_emu_last_addr == 0x2000);

    // A read across the end of a bank is split, because the device steps its own address on but not the
    // register. The media of the emulator lies in every bank, so the two pieces come from its two ends.
    for (i = 0; i < 8; i++) {
        s_emu_media[EMU_CAPACITY - 8 + i] = (uint8_t)(0xA0 + i);
        s_emu_media[i] = (uint8_t)(0xB0 + i);
    }
    memset(read, 0, sizeof(read));
    CHECK(pifNorFlash_Read(&s_flash, 0x00FFFFF8, read, 16));
    for (i = 0; i < 8; i++) {
        CHECK(read[i] == 0xA0 + i && read[8 + i] == 0xB0 + i);
    }
    CHECK(s_emu_ear == 1 && s_emu_last_addr == 0x01000000);

    // A program across it is split as well, at the page boundary that the bank boundary is.
    CHECK(pifNorFlash_EraseSector(&s_flash, 0x00FFF000));
    CHECK(pifNorFlash_EraseSector(&s_flash, 0x01000000));
    _fill(data, 16, 0x77);
    CHECK(pifNorFlash_Program(&s_flash, 0x00FFFFF8, data, 16));
    CHECK(!s_emu_crossed_page && !s_emu_ignored);
    memset(read, 0, sizeof(read));
    CHECK(pifNorFlash_Read(&s_flash, 0x00FFFFF8, read, 16));
    CHECK(!memcmp(data, read, 16));

    // Past the end of the device nothing goes out at all.
    CHECK(!pifNorFlash_Read(&s_flash, 0x01FFFFF8, read, 16) && pif_error == E_INVALID_PARAM);
}

#endif  // PIF_USE_NOR_FLASH_EXTENDED_ADDRESS

static const struct {
    void (*run)(void);
    const char *p_name;
} s_tests[] = {
    { testInit, "init" },
    { testClear, "clear gives the device back" },
    { testProgramRead, "program and read" },
    { testEraseSector, "erase sector" },
    { testEraseBlock, "erase 32KB and 64KB blocks" },
    { testEraseBlockLeftAlone, "block erase left alone" },
    { testReadCommand, "read command and its dummy bytes" },
    { testEraseLeftAlone, "erase left alone" },
#ifdef PIF_USE_NOR_FLASH_EXTENDED_ADDRESS
    { testExtendedAddress, "extended address register past 16MB" },
#endif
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
        printf("pif_nor_flash: setup failed (%d)\n", pif_error);
        return 1;
    }

    printf("pif_nor_flash\n");
    for (t = 0; t < sizeof(s_tests) / sizeof(s_tests[0]); t++) {
        s_failed = FALSE;
        (*s_tests[t].run)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", s_tests[t].p_name);
        if (s_failed) failed++;
    }
    pifNorFlash_Clear(&s_flash);
    _emuClear();
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
