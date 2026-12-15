// SPDX-License-Identifier: BSD-3-Clause
// PifDeviceReg over pif_i2c and pif_spi: the same register functions on both buses, and the background
// transfers. The SPI side listens on the wire: a chip select opens a frame, the transfer that comes first
// carries the internal address and the one after it the data, and a frame of a single transfer is a raw one.
#include "communication/pif_i2c.h"
#include "communication/pif_spi.h"

#include <stdio.h>
#include <time.h>


#define REG_COUNT		256
#define LOG_SIZE		16

// Works regardless of NDEBUG, and reports where the failure happened.
#define CHECK(COND) \
    do { \
        if (!(COND)) { \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #COND); \
            s_failed = TRUE; \
            return; \
        } \
    } while (0)

typedef struct
{
    uint32_t iaddr;
    uint8_t isize;
    size_t size;
} Call;

static BOOL s_failed;

static PifI2cPort s_i2c_port;
static PifSpiPort s_spi_port;
static PifI2cDevice *s_p_i2c;
static PifSpiDevice *s_p_spi, *s_p_other;

// One register file behind each bus.
static uint8_t s_regs[REG_COUNT];

static Call s_reads[LOG_SIZE], s_writes[LOG_SIZE];
static int s_read_count, s_write_count;

static PifI2cReturn s_i2c_answer;		// What act_read answers for a read that does not fail.
static PifI2cReturn s_i2c_write_answer;	// What act_write answers for a write that does not fail.
static BOOL s_fail;						// The next transfer fails.
static int s_recover_count;
// The background actions are not wired by default, so every other test here runs the fallback to
// act_read and act_write that a port without them keeps.
static int s_i2c_start_read_count, s_i2c_start_write_count;
static PifI2cReturn s_i2c_check_answer;	// What act_check answers.
static int s_i2c_check_count;

static int s_spi_recover_count;			// Times act_recover was called
static BOOL s_spi_busy;					// What act_is_busy answers.
static int s_start_transfer_count, s_transfer_count;
static int s_spi_calls;					// Transfers inside the frame a chip select opened
static uint32_t s_spi_iaddr;			// The internal address the frame carries
static uint8_t s_spi_isize;

static const char *s_bus_name;


static uint32_t _timer1us(void)
{
    return (uint32_t)clock() * (1000000 / CLOCKS_PER_SEC);
}

static BOOL _regRead(uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
    if (s_read_count < LOG_SIZE) {
        s_reads[s_read_count].iaddr = iaddr;
        s_reads[s_read_count].isize = isize;
        s_reads[s_read_count].size = size;
    }
    s_read_count++;
    if (s_fail) {
        s_fail = FALSE;
        return FALSE;
    }
    if (iaddr + size > REG_COUNT) return FALSE;
    memcpy(p_data, s_regs + iaddr, size);
    return TRUE;
}

static BOOL _regWrite(uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
    if (s_write_count < LOG_SIZE) {
        s_writes[s_write_count].iaddr = iaddr;
        s_writes[s_write_count].isize = isize;
        s_writes[s_write_count].size = size;
    }
    s_write_count++;
    if (s_fail) {
        s_fail = FALSE;
        return FALSE;
    }
    if (iaddr + size > REG_COUNT) return FALSE;
    memcpy(s_regs + iaddr, p_data, size);
    return TRUE;
}

static PifI2cReturn _i2cRead(PifI2cDevice *p_owner, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
    return _regRead(iaddr, isize, p_data, size) ? s_i2c_answer : IR_ERROR;
}

static PifI2cReturn _i2cWrite(PifI2cDevice *p_owner, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
    return _regWrite(iaddr, isize, p_data, size) ? s_i2c_write_answer : IR_ERROR;
}

// The background way of moving the same bytes: it answers what s_i2c_answer says, as the blocking one
// does, and counts itself so a test can say which action carried a transfer.
static PifI2cReturn _i2cStartRead(PifI2cDevice *p_owner, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
    s_i2c_start_read_count++;
    return _regRead(iaddr, isize, p_data, size) ? s_i2c_answer : IR_ERROR;
}

static PifI2cReturn _i2cStartWrite(PifI2cDevice *p_owner, uint32_t iaddr, uint8_t isize, uint8_t *p_data, size_t size)
{
    s_i2c_start_write_count++;
    return _regWrite(iaddr, isize, p_data, size) ? s_i2c_write_answer : IR_ERROR;
}

static PifI2cReturn _i2cCheck(PifI2cDevice *p_owner)
{
    s_i2c_check_count++;
    return s_i2c_check_answer;
}

static void _i2cRecover(PifI2cDevice *p_owner)
{
    s_recover_count++;
}

static void _spiRecover(PifSpiDevice *p_owner)
{
    (void)p_owner;
    s_spi_recover_count++;
}

static void _actSpiSelect(PifSpiDevice *p_owner, BOOL select)
{
    (void)p_owner;
    if (select) s_spi_calls = 0;
}

// The address of the frame, from the bytes that came first in it.
static void _spiHeader(const uint8_t *p_write, size_t size)
{
    size_t i;

    s_spi_iaddr = 0;
    s_spi_isize = (uint8_t)size;
    for (i = 0; i < size; i++) s_spi_iaddr = (s_spi_iaddr << 8) | (p_write ? p_write[i] : 0);
}

/**
 * One transfer of the frame. The first carries the internal address, or is a raw transfer of the device
 * when nothing follows it; the one after it carries the data of a register access.
 */
static BOOL _spiFrame(const uint8_t *p_write, uint8_t *p_read, size_t size, BOOL background)
{
    if (!s_spi_calls++) {
        if (background) {
            s_start_transfer_count++;
            if (s_fail) {
                s_fail = FALSE;
                return FALSE;
            }
            if (p_read) memset(p_read, 0x5A, size);
        }
        else {
            // Counted as a raw transfer until a second one shows the frame was a register access.
            s_transfer_count++;
            if (p_read) memset(p_read, 0xA5, size);
        }
        _spiHeader(p_write, size);
        return TRUE;
    }

    s_transfer_count--;
    if (p_read) return _regRead(s_spi_iaddr, s_spi_isize, p_read, size);
    return _regWrite(s_spi_iaddr, s_spi_isize, (uint8_t *)p_write, size);
}

static BOOL _actSpiTransfer(PifSpiPort *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
    (void)p_owner;
    return _spiFrame(p_write, p_read, size, FALSE);
}

static BOOL _actSpiStartTransfer(PifSpiPort *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
    (void)p_owner;
    return _spiFrame(p_write, p_read, size, TRUE);
}

static BOOL _actSpiIsBusy(PifSpiPort *p_owner)
{
    (void)p_owner;
    return s_spi_busy;
}

static BOOL _setUp(void)
{
    int i;

    pifI2cPort_Clear(&s_i2c_port);
    pifSpiPort_Clear(&s_spi_port);
    if (!pifI2cPort_Init(&s_i2c_port, PIF_ID_AUTO, 2)) return FALSE;
    if (!pifSpiPort_Init(&s_spi_port, PIF_ID_AUTO, 2)) return FALSE;
    s_i2c_port.act_read = _i2cRead;
    s_i2c_port.act_write = _i2cWrite;
    s_i2c_port.act_recover = _i2cRecover;
    s_spi_port.act_select = _actSpiSelect;
    s_spi_port.act_transfer = _actSpiTransfer;
    s_spi_port.act_recover = _spiRecover;
    s_p_i2c = pifI2cPort_AddDevice(&s_i2c_port, PIF_ID_AUTO, 0x50, NULL);
    s_p_spi = pifSpiPort_AddDevice(&s_spi_port, PIF_ID_AUTO, 0, SDT_REG, NULL);
    s_p_other = pifSpiPort_AddDevice(&s_spi_port, PIF_ID_AUTO, 0, SDT_REG, NULL);
    if (!s_p_spi || !s_p_other) return FALSE;
    if (!s_p_i2c) return FALSE;

    for (i = 0; i < REG_COUNT; i++) s_regs[i] = (uint8_t)(i * 3 + 1);
    s_read_count = s_write_count = 0;
    s_i2c_answer = IR_COMPLETE;
    s_i2c_write_answer = IR_COMPLETE;
    s_fail = FALSE;
    s_recover_count = 0;
    s_i2c_start_read_count = s_i2c_start_write_count = 0;
    s_i2c_check_answer = IR_WAIT;
    s_i2c_check_count = 0;
    s_spi_busy = FALSE;
    s_spi_recover_count = 0;
    s_start_transfer_count = s_transfer_count = 0;
    s_spi_calls = 0;
    return TRUE;
}


// The register functions, run on each bus by _testOnBothBuses().
static void _registerFunctions(PifDeviceReg *p_device)
{
    uint8_t byte, bytes[4];
    uint16_t word;

    CHECK(pifDeviceReg_ReadRegByte(p_device, 0x10, &byte) && byte == s_regs[0x10]);
    CHECK(s_read_count == 1 && s_reads[0].iaddr == 0x10 && s_reads[0].isize == 1 && s_reads[0].size == 1);

    // Words go high byte first.
    s_regs[0x20] = 0x12;
    s_regs[0x21] = 0x34;
    CHECK(pifDeviceReg_ReadRegWord(p_device, 0x20, &word) && word == 0x1234);
    CHECK(pifDeviceReg_WriteRegWord(p_device, 0x22, 0xABCD) && s_regs[0x22] == 0xAB && s_regs[0x23] == 0xCD);

    CHECK(pifDeviceReg_WriteRegByte(p_device, 0x30, 0x77) && s_regs[0x30] == 0x77);
    bytes[0] = 1; bytes[1] = 2; bytes[2] = 3; bytes[3] = 4;
    CHECK(pifDeviceReg_WriteRegBytes(p_device, 0x40, bytes, 4) && !memcmp(s_regs + 0x40, bytes, 4));
    memset(bytes, 0, sizeof(bytes));
    CHECK(pifDeviceReg_ReadRegBytes(p_device, 0x40, bytes, 4) && bytes[0] == 1 && bytes[3] == 4);

    // A field under a mask: the other bits stay, and nothing is written when it does not change.
    s_regs[0x50] = 0xF0;
    CHECK(pifDeviceReg_ReadRegBit8(p_device, 0x50, 0x30, &byte) && byte == 0x30);
    CHECK(pifDeviceReg_WriteRegBit8(p_device, 0x50, 0x0C, 0x08) && s_regs[0x50] == 0xF8);
    s_write_count = 0;
    CHECK(pifDeviceReg_WriteRegBit8(p_device, 0x50, 0x0C, 0x08) && !s_write_count);
    CHECK(!pifDeviceReg_WriteRegBit8(p_device, 0x50, 0x0C, 0x10) && pif_error == E_WRONG_DATA);

    s_regs[0x60] = 0x12;
    s_regs[0x61] = 0x34;
    CHECK(pifDeviceReg_ReadRegBit16(p_device, 0x60, 0x0FF0, &word) && word == 0x0230);
    CHECK(pifDeviceReg_WriteRegBit16(p_device, 0x60, 0x0FF0, 0x0560) && s_regs[0x60] == 0x15 && s_regs[0x61] == 0x64);

    // Longer than max_transfer_size: pieces, each from its own address.
    p_device->max_transfer_size = 4;
    s_read_count = 0;
    CHECK(pifDeviceReg_Read(p_device, 0x80, 1, bytes, 0) && !s_read_count);
    {
        uint8_t data[10];

        CHECK(pifDeviceReg_Read(p_device, 0x80, 1, data, 10) && !memcmp(data, s_regs + 0x80, 10));
        CHECK(s_read_count == 3 && s_reads[1].iaddr == 0x84 && s_reads[2].iaddr == 0x88 && s_reads[2].size == 2);
    }
    p_device->max_transfer_size = 0;

    // A failed transfer.
    s_fail = TRUE;
    CHECK(!pifDeviceReg_ReadRegByte(p_device, 0x10, &byte));
    CHECK(!pifDeviceReg_IsBusy(p_device));
}

static void _testOnBothBuses(void)
{
    CHECK(_setUp());
    s_bus_name = "i2c";
    _registerFunctions(&s_p_i2c->parent);
    CHECK(!s_failed && s_i2c_port.error_count == 1);

    CHECK(_setUp());
    s_bus_name = "spi";
    _registerFunctions(&pifSpiDevice_Reg(s_p_spi)->reg);
    CHECK(!s_failed && s_spi_port.error_count == 1);
}

static void _testNullDevice(void)
{
    uint8_t byte;

    CHECK(_setUp());
    pif_error = E_SUCCESS;
    CHECK(!pifDeviceReg_ReadRegByte(NULL, 0, &byte) && pif_error == E_INVALID_PARAM);
    CHECK(!pifDeviceReg_WriteRegByte(NULL, 0, 0));
    CHECK(!pifDeviceReg_StartRead(NULL, 0, 1, &byte, 1));
    CHECK(!pifDeviceReg_StartWrite(NULL, 0, 1, &byte, 1) && pif_error == E_INVALID_PARAM);
    CHECK(pifDeviceReg_CheckTransfer(NULL) == DRS_IDLE && !pifDeviceReg_IsBusy(NULL));
}

static void _testDefaults(void)
{
    CHECK(_setUp());
    CHECK(s_p_i2c->parent.timeout == 10 && pifSpiDevice_Reg(s_p_spi)->reg.timeout == 10);
    CHECK(s_p_i2c->parent._state == DRS_IDLE && pifSpiDevice_Reg(s_p_spi)->reg._state == DRS_IDLE);
    CHECK(s_p_i2c->addr == 0x50 && s_p_i2c->_p_port == &s_i2c_port && s_p_spi->_p_port == &s_spi_port);
}

static void _testI2cBackground(void)
{
    PifDeviceReg *p_device;
    PifI2cDevice *p_other;
    uint8_t data[4], byte;

    CHECK(_setUp());
    p_device = &s_p_i2c->parent;
    p_other = pifI2cPort_AddDevice(&s_i2c_port, PIF_ID_AUTO, 0x51, NULL);
    CHECK(p_other);
    s_i2c_answer = IR_WAIT;

    CHECK(pifDeviceReg_StartReadRegBytes(p_device, 0x10, data, 4));
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_RUN);
    // The port is held for every device on it while the read runs.
    CHECK(pifDeviceReg_IsBusy(p_device) && pifDeviceReg_IsBusy(&p_other->parent));
    CHECK(!pifDeviceReg_ReadRegByte(&p_other->parent, 0, &byte) && pif_error == E_INVALID_STATE);
    CHECK(!pifDeviceReg_StartRead(&p_other->parent, 0, 1, &byte, 1) && pif_error == E_INVALID_STATE);
    CHECK(pifDeviceReg_CheckTransfer(&p_other->parent) == DRS_IDLE);
    CHECK(!pifI2cPort_RemoveDevice(&s_i2c_port, s_p_i2c) && pif_error == E_INVALID_STATE);

    pifI2cPort_sigEndTransfer(&s_i2c_port, TRUE);
    pifI2cPort_sigEndTransfer(&s_i2c_port, FALSE);		// A second signal changes nothing.
    // The end gave the port back there and then, before anyone asked what the read did, so another device
    // may begin...
    CHECK(!pifDeviceReg_IsBusy(p_device) && !pifDeviceReg_IsBusy(&p_other->parent));
    CHECK(pifDeviceReg_StartRead(&p_other->parent, 0, 1, &byte, 1));
    CHECK(pifDeviceReg_IsBusy(p_device));
    // ...while the first read waits on its own device, with its data, and is reported once.
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_COMPLETE);
    CHECK(!memcmp(data, s_regs + 0x10, 4));
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_IDLE);

    pifI2cPort_sigEndTransfer(&s_i2c_port, TRUE);
    CHECK(pifDeviceReg_CheckTransfer(&p_other->parent) == DRS_COMPLETE && !pifDeviceReg_IsBusy(p_device));

    // Larger than max_transfer_size, a background read is refused.
    p_device->max_transfer_size = 2;
    CHECK(!pifDeviceReg_StartRead(p_device, 0, 1, data, 4) && pif_error == E_INVALID_PARAM);
}

static void _testI2cTimeout(void)
{
    PifDeviceReg *p_device;
    uint8_t data[2];

    CHECK(_setUp());
    p_device = &s_p_i2c->parent;
    s_i2c_answer = IR_WAIT;

    CHECK(pifDeviceReg_StartRead(p_device, 0, 1, data, 2));
    pif_cumulative_timer1ms += p_device->timeout + 1;
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_ERROR && pif_error == E_TIMEOUT);
    CHECK(s_recover_count == 1 && s_i2c_port.error_count == 1 && !pifDeviceReg_IsBusy(p_device));
}

static void _testI2cBackgroundWrite(void)
{
    PifDeviceReg *p_device;
    PifI2cDevice *p_other;
    uint8_t data[2] = { 0x12, 0x34 };

    CHECK(_setUp());
    p_device = &s_p_i2c->parent;
    p_other = pifI2cPort_AddDevice(&s_i2c_port, PIF_ID_AUTO, 0x51, NULL);
    CHECK(p_other);
    s_i2c_write_answer = IR_WAIT;

    CHECK(pifDeviceReg_StartWriteRegBytes(p_device, 0x10, data, 2));
    CHECK(s_write_count == 1 && s_writes[0].iaddr == 0x10 && s_writes[0].isize == 1 && s_writes[0].size == 2);
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_RUN);
    // The port is held for every device on it while the write runs.
    CHECK(!pifDeviceReg_StartWrite(&p_other->parent, 0, 0, data, 2) && pif_error == E_INVALID_STATE);
    CHECK(!pifDeviceReg_WriteRegByte(&p_other->parent, 0, 0) && pif_error == E_INVALID_STATE);
    // A call the port refused is counted, as a transfer that failed is. PifSpiPort.error_count counts the
    // same two things, so a driver that reads one reads the other the same way.
    CHECK(s_i2c_port.error_count == 2);
    // The end of the write gives the port back, and what it did waits on the device until it is asked.
    pifI2cPort_sigEndTransfer(&s_i2c_port, TRUE);
    CHECK(!pifDeviceReg_IsBusy(&p_other->parent) && !pifDeviceReg_IsBusy(p_device));
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_COMPLETE && !pifDeviceReg_IsBusy(p_device));

    // Then the other device writes, and a failed end is reported once.
    CHECK(pifDeviceReg_StartWrite(&p_other->parent, 0, 0, data, 2));
    CHECK(s_write_count == 2 && s_writes[1].isize == 0 && s_writes[1].size == 2);
    pifI2cPort_sigEndTransfer(&s_i2c_port, FALSE);
    CHECK(pifDeviceReg_CheckTransfer(&p_other->parent) == DRS_ERROR && s_i2c_port.error_count == 3);
    CHECK(pifDeviceReg_CheckTransfer(&p_other->parent) == DRS_IDLE);

    // A write the port makes at once is still reported once. No data sends the internal address alone.
    s_i2c_write_answer = IR_COMPLETE;
    CHECK(pifDeviceReg_StartWrite(p_device, 0x20, 1, data, 0) && s_writes[2].size == 0);
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_COMPLETE);

    // A write the port refuses gives the port back at once.
    s_fail = TRUE;
    CHECK(!pifDeviceReg_StartWrite(p_device, 0x20, 1, data, 2) && !pifDeviceReg_IsBusy(p_device));
    CHECK(s_i2c_port.error_count == 4);

    // Larger than max_transfer_size, a background write is refused, as a read is.
    p_device->max_transfer_size = 1;
    CHECK(!pifDeviceReg_StartWrite(p_device, 0, 1, data, 2) && pif_error == E_INVALID_PARAM);
}

// A port that gives both ways of moving bytes: blocking transfers go out through act_read and act_write,
// started ones through act_start_read and act_start_write, and nothing crosses over.
static void _testI2cStartActions(void)
{
    PifDeviceReg *p_device;
    uint8_t data[4], byte;

    CHECK(_setUp());
    p_device = &s_p_i2c->parent;
    s_i2c_port.act_start_read = _i2cStartRead;
    s_i2c_port.act_start_write = _i2cStartWrite;
    s_i2c_port.act_check = _i2cCheck;

    // A blocking read goes to act_read, which is the way that waits, and never to the background action.
    CHECK(pifDeviceReg_ReadRegByte(p_device, 0x10, &byte) && byte == s_regs[0x10]);
    CHECK(s_read_count == 1 && !s_i2c_start_read_count && !s_i2c_check_count);
    CHECK(!pifI2cPort_IsHeld(&s_i2c_port));
    CHECK(pifDeviceReg_WriteRegByte(p_device, 0x30, 0x77) && s_regs[0x30] == 0x77);
    CHECK(s_write_count == 1 && !s_i2c_start_write_count);

    // A started read goes the other way, and holds the port until it is reported over.
    s_i2c_answer = IR_WAIT;			// The background way does not wait.
    s_i2c_write_answer = IR_WAIT;
    CHECK(pifDeviceReg_StartReadRegBytes(p_device, 0x10, data, 4));
    CHECK(s_i2c_start_read_count == 1 && s_read_count == 2);
    CHECK(pifI2cPort_IsHeld(&s_i2c_port));
    // act_check reports it: the port says IR_WAIT until it is over.
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_RUN && s_i2c_check_count == 1);
    s_i2c_check_answer = IR_COMPLETE;
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_COMPLETE && !memcmp(data, s_regs + 0x10, 4));
    CHECK(!pifI2cPort_IsHeld(&s_i2c_port));

    // And a started write the same way, ended by the signal instead.
    s_i2c_check_answer = IR_WAIT;
    data[0] = 0x5A;
    CHECK(pifDeviceReg_StartWriteRegBytes(p_device, 0x40, data, 1));
    CHECK(s_i2c_start_write_count == 1 && s_write_count == 2 && s_regs[0x40] == 0x5A);
    pifI2cPort_sigEndTransfer(&s_i2c_port, TRUE);
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_COMPLETE);

    // A background action that refuses gives the port back at once and counts the error.
    s_fail = TRUE;
    CHECK(!pifDeviceReg_StartRead(p_device, 0x10, 1, data, 4));
    CHECK(s_i2c_start_read_count == 2 && !pifI2cPort_IsHeld(&s_i2c_port) && s_i2c_port.error_count == 1);

    // The port left without the background actions falls back to the blocking ones, as every port in the
    // tree did before they existed.
    CHECK(_setUp());
    p_device = &s_p_i2c->parent;
    s_i2c_answer = IR_COMPLETE;
    CHECK(pifDeviceReg_StartReadRegBytes(p_device, 0x10, data, 4));
    CHECK(!s_i2c_start_read_count && s_read_count == 1);
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_COMPLETE && !memcmp(data, s_regs + 0x10, 4));
    CHECK(!pifI2cPort_IsHeld(&s_i2c_port));
    CHECK(!pifI2cPort_IsHeld(NULL));
}

static void _testSpiBackgroundWrite(void)
{
    PifDeviceReg *p_device;
    uint8_t data[2] = { 0x56, 0x78 };

    CHECK(_setUp());
    p_device = &pifSpiDevice_Reg(s_p_spi)->reg;

    // Without act_start_write the write is made at once, so it has already ended and given the bus back
    // when the start returns -- and is still reported once.
    CHECK(pifDeviceReg_StartWriteRegBytes(p_device, 0x30, data, 2) && !memcmp(s_regs + 0x30, data, 2));
    CHECK(!pifDeviceReg_IsBusy(p_device));
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_COMPLETE && !pifDeviceReg_IsBusy(p_device));
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_IDLE);

    s_spi_port.act_start_transfer = _actSpiStartTransfer;
    s_spi_port.act_is_busy = _actSpiIsBusy;
    s_spi_busy = TRUE;
    CHECK(pifDeviceReg_StartWrite(p_device, 0x40, 1, data, 2));
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_RUN);
    s_spi_busy = FALSE;
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_COMPLETE && !memcmp(s_regs + 0x40, data, 2));

    s_fail = TRUE;
    CHECK(!pifDeviceReg_StartWrite(p_device, 0x40, 1, data, 2) && pif_error == E_TRANSFER_FAILED);
    CHECK(!pifDeviceReg_IsBusy(p_device) && s_spi_port.error_count == 1);
}

static void _testSpiBackgroundWithoutStartRead(void)
{
    PifDeviceReg *p_device;
    uint8_t data[3];

    CHECK(_setUp());
    p_device = &pifSpiDevice_Reg(s_p_spi)->reg;

    // The read is made at once, so the bus is free again when the start returns and the data is already
    // in the buffer -- and it is still reported once.
    CHECK(pifDeviceReg_StartRead(p_device, 0x30, 1, data, 3));
    CHECK(!memcmp(data, s_regs + 0x30, 3));
    CHECK(!pifDeviceReg_IsBusy(p_device));
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_COMPLETE);
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_IDLE && !pifDeviceReg_IsBusy(p_device));

    s_fail = TRUE;
    CHECK(!pifDeviceReg_StartRead(p_device, 0x30, 1, data, 3) && pif_error == E_TRANSFER_FAILED);
    CHECK(!pifDeviceReg_IsBusy(p_device) && s_spi_port.error_count == 1);
}

static void _testSpiBackgroundSignal(void)
{
    PifDeviceReg *p_device;
    PifSpiDevice *p_other;
    uint16_t errors;
    uint8_t data[3], byte = 0;

    // _setUp() builds the port again, so the devices are only taken from it after that.
    CHECK(_setUp());
    p_other = s_p_other;
    p_device = &pifSpiDevice_Reg(s_p_spi)->reg;
    s_spi_port.act_start_transfer = _actSpiStartTransfer;

    CHECK(pifDeviceReg_StartRead(p_device, 0x30, 1, data, 3));
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_RUN);
    CHECK(!pifDeviceReg_WriteRegByte(&pifSpiDevice_Reg(p_other)->reg, 0, 0) && pif_error == E_INVALID_STATE);
    CHECK(!pifSpiDevice_Transfer(p_other, &byte, NULL, 1) && pif_error == E_INVALID_STATE);

    // An end the bus cannot see for itself, so this is where it is counted.
    errors = s_spi_port.error_count;
    pifSpiPort_sigEndTransfer(&s_spi_port, FALSE);
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_ERROR && s_spi_port.error_count == errors + 1);
    CHECK(!pifDeviceReg_IsBusy(p_device));
}

static void _testSpiBackgroundPolled(void)
{
    PifDeviceReg *p_device;
    uint8_t data[3];

    CHECK(_setUp());
    p_device = &pifSpiDevice_Reg(s_p_spi)->reg;
    s_spi_port.act_start_transfer = _actSpiStartTransfer;
    s_spi_port.act_is_busy = _actSpiIsBusy;

    s_spi_busy = TRUE;
    CHECK(pifDeviceReg_StartRead(p_device, 0x30, 1, data, 3));
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_RUN);
    s_spi_busy = FALSE;
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_COMPLETE);

    // Without an end, the timeout gives the port back.
    s_spi_busy = TRUE;
    CHECK(pifDeviceReg_StartRead(p_device, 0x30, 1, data, 3));
    pif_cumulative_timer1ms += p_device->timeout + 1;
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_ERROR && pif_error == E_TIMEOUT);
    CHECK(!pifDeviceReg_IsBusy(p_device));
}

static void _testSpiTransfer(void)
{
    uint8_t write[4] = { 1, 2, 3, 4 }, read[4];
    PifSpiDevice *p_other;

    CHECK(_setUp());
    p_other = s_p_other;
    CHECK(pifSpiDevice_Transfer(s_p_spi, write, read, 4) && s_transfer_count == 1 && read[0] == 0xA5);
    CHECK(!pifSpiDevice_Transfer(s_p_spi, NULL, NULL, 4) && pif_error == E_INVALID_PARAM);

    // Without act_start_transfer a background transfer is made at once.
    CHECK(pifSpiDevice_StartTransfer(s_p_spi, write, read, 4) && s_transfer_count == 2);
    CHECK(pifDeviceReg_CheckTransfer(&pifSpiDevice_Reg(s_p_spi)->reg) == DRS_COMPLETE);

    s_spi_port.act_start_transfer = _actSpiStartTransfer;
    CHECK(pifSpiDevice_StartTransfer(s_p_spi, write, read, 4) && s_start_transfer_count == 1 && read[0] == 0x5A);
    CHECK(pifDeviceReg_CheckTransfer(&pifSpiDevice_Reg(s_p_spi)->reg) == DRS_RUN);

    // No other device gets on while the bus is held for this one.
    CHECK(!pifSpiDevice_StartTransfer(p_other, write, NULL, 4) && pif_error == E_INVALID_STATE);
    pifSpiPort_sigEndTransfer(&s_spi_port, TRUE);
    CHECK(pifDeviceReg_CheckTransfer(&pifSpiDevice_Reg(s_p_spi)->reg) == DRS_COMPLETE);

    CHECK(pifSpiDevice_StartTransfer(p_other, write, NULL, 4));
    pifSpiPort_sigEndTransfer(&s_spi_port, TRUE);
    CHECK(pifDeviceReg_CheckTransfer(&pifSpiDevice_Reg(p_other)->reg) == DRS_COMPLETE);

    s_fail = TRUE;
    CHECK(!pifSpiDevice_StartTransfer(s_p_spi, write, NULL, 4) && pif_error == E_TRANSFER_FAILED);
    CHECK(!pifDeviceReg_IsBusy(&pifSpiDevice_Reg(s_p_spi)->reg));
}

/**
 * A transfer of this bus that ran past the device timeout is given up on, and the port is told so it can
 * stop it: until it has, the port goes on moving bytes into a buffer the caller is free to reuse, and
 * towards a signal that would end whichever transfer has begun by then. pif_i2c has always had the hook;
 * this is the same thing said on SPI, so a port of either bus is written the same way.
 */
static void _testSpiTimeout(void)
{
    PifDeviceReg *p_device;
    uint8_t data[2];

    CHECK(_setUp());
    p_device = &pifSpiDevice_Reg(s_p_spi)->reg;
    s_spi_port.act_start_transfer = _actSpiStartTransfer;

    CHECK(pifDeviceReg_StartRead(p_device, 0, 1, data, 2));
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_RUN && s_spi_recover_count == 0);
    pif_cumulative_timer1ms += p_device->timeout + 1;
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_ERROR && pif_error == E_TIMEOUT);
    CHECK(s_spi_recover_count == 1 && !pifDeviceReg_IsBusy(p_device) && !pifSpiPort_IsHeld(&s_spi_port));

    // A port without the hook is left as it was: the bus is given back either way.
    CHECK(_setUp());
    p_device = &pifSpiDevice_Reg(s_p_spi)->reg;
    s_spi_port.act_start_transfer = _actSpiStartTransfer;
    s_spi_port.act_recover = NULL;
    CHECK(pifDeviceReg_StartRead(p_device, 0, 1, data, 2));
    pif_cumulative_timer1ms += p_device->timeout + 1;
    CHECK(pifDeviceReg_CheckTransfer(p_device) == DRS_ERROR && s_spi_recover_count == 0);
    CHECK(!pifSpiPort_IsHeld(&s_spi_port));
}

/**
 * A write with no data is the internal address alone -- a command byte, say -- and both buses send it. I2C
 * has always done so; SPI dropped the call, blocking and started alike, which made the same driver behave
 * two ways on the two buses. A read of nothing has nothing to ask for, and neither bus sends one.
 */
static void _testZeroLengthWrite(void)
{
    PifDeviceReg *p_spi, *p_i2c;
    uint8_t data[1] = { 0 };
    int transfers;

    CHECK(_setUp());
    p_spi = &pifSpiDevice_Reg(s_p_spi)->reg;
    p_i2c = &s_p_i2c->parent;

    // SPI, blocking: the chip select frames one transfer, the address, and nothing follows it.
    transfers = s_transfer_count;
    CHECK(pifDeviceReg_Write(p_spi, 0x20, 1, data, 0));
    CHECK(s_transfer_count == transfers + 1 && s_spi_iaddr == 0x20 && s_spi_isize == 1);
    CHECK(s_write_count == 0);

    // SPI, started: the same frame, and over as soon as the address has gone, so no background transfer
    // is asked for and the bus is free again.
    transfers = s_transfer_count;
    s_spi_port.act_start_transfer = _actSpiStartTransfer;
    CHECK(pifDeviceReg_StartWrite(p_spi, 0x21, 1, data, 0));
    CHECK(pifDeviceReg_CheckTransfer(p_spi) == DRS_COMPLETE);
    CHECK(s_transfer_count == transfers + 1 && s_spi_iaddr == 0x21 && s_start_transfer_count == 0);
    CHECK(s_write_count == 0 && !pifSpiPort_IsHeld(&s_spi_port));

    // I2C does what it always did, which is what the two now agree on.
    CHECK(pifDeviceReg_Write(p_i2c, 0x22, 1, data, 0));
    CHECK(s_write_count == 1 && s_writes[0].iaddr == 0x22 && s_writes[0].isize == 1 && s_writes[0].size == 0);

    // A read of nothing sends nothing, on either bus.
    transfers = s_transfer_count;
    CHECK(pifDeviceReg_Read(p_spi, 0x20, 1, data, 0));
    CHECK(pifDeviceReg_Read(p_i2c, 0x20, 1, data, 0));
    CHECK(s_transfer_count == transfers && s_read_count == 0);
}

static void _testI2cTemporaryDevice(void)
{
    PifI2cDevice *p_temp;
    uint8_t byte;

    CHECK(_setUp());
    p_temp = pifI2cPort_TemporaryDevice(&s_i2c_port, 0x60, NULL);
    CHECK(p_temp && p_temp->addr == 0x60 && p_temp->parent.timeout == 10);
    CHECK(pifDeviceReg_ReadRegByte(&p_temp->parent, 0x10, &byte) && byte == s_regs[0x10]);
    // Detect functions pass what pifI2cPort_TemporaryDevice() gave, NULL included.
    CHECK(!pifDeviceReg_ReadRegByte((PifDeviceReg *)NULL, 0x10, &byte));
}


static const struct {
    void (*run)(void);
    const char *p_name;
} s_tests[] = {
    { _testOnBothBuses, "register functions on i2c and spi" },
    { _testNullDevice, "null device" },
    { _testDefaults, "defaults" },
    { _testI2cBackground, "i2c background read" },
    { _testI2cTimeout, "i2c timeout" },
    { _testI2cBackgroundWrite, "i2c background write" },
    { _testI2cStartActions, "i2c background actions of its own" },
    { _testSpiBackgroundWrite, "spi background write" },
    { _testSpiBackgroundWithoutStartRead, "spi background read made at once" },
    { _testSpiBackgroundSignal, "spi background read ended by signal" },
    { _testSpiBackgroundPolled, "spi background read polled" },
    { _testSpiTransfer, "spi transfer" },
    { _testSpiTimeout, "spi timeout" },
    { _testZeroLengthWrite, "write of no data on both buses" },
    { _testI2cTemporaryDevice, "i2c temporary device" },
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
        printf("pif_device_reg: setup failed (%d)\n", pif_error);
        return 1;
    }

    printf("pif_device_reg\n");
    for (t = 0; t < sizeof(s_tests) / sizeof(s_tests[0]); t++) {
        s_failed = FALSE;
        s_bus_name = NULL;
        (*s_tests[t].run)();
        printf("  %s %s%s%s\n", s_failed ? "FAIL" : "ok  ", s_tests[t].p_name,
                s_failed && s_bus_name ? " on " : "", s_failed && s_bus_name ? s_bus_name : "");
        if (s_failed) failed++;
    }
    pifI2cPort_Clear(&s_i2c_port);
    pifSpiPort_Clear(&s_spi_port);
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
