// SPDX-License-Identifier: BSD-3-Clause
// PifPmw3901 against a PMW3901 in memory on a fake SPI port: the shape of a read and of a write on the wire,
// the setup with its reset, its register list and the two branches the device chooses between, the motion
// burst and what makes a reading worth having, and the task that reads the movement out.
#include "pmw3901_emu.h"

#include "../source/sensor/flow/pif_pmw3901.c"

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

#define FLOW_CS			((PifContext *)1)

// Registers of the list that is written whatever the device says of itself: the three lists and the one
// write of the first branch. The second branch adds three more.
#define FLOW_LIST_WRITES	(SEQ_COUNT(c_init_first) + 1 + SEQ_COUNT(c_init_second) + \
                             SEQ_COUNT(c_init_last) - 2)
#define FLOW_TUNED_WRITES	(SEQ_COUNT(c_init_tuned) + 2)

// The reset, then the whole list. The two entries of the list that are waits are not writes.
#define FLOW_SETUP_WRITES	(1 + FLOW_LIST_WRITES)


static BOOL s_failed;
static uint32_t s_now_us;

static PifSpiPort s_port;
static Pmw3901Emu s_emu;
static PifPmw3901 s_flow;

static int s_reads;					// Readings reported through the read event
static BOOL s_result;
static PifPmw3901Motion s_motion;


static uint32_t _timer1us(void)
{
    return s_now_us;
}

static void _actSelect(PifSpiDevice *p_device, BOOL select)
{
    if (p_device->_p_context != FLOW_CS) return;
    pmw3901Emu_Select(&s_emu, select);
}

static BOOL _actTransfer(PifSpiPort *p_port, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
    (void)p_port;
    return pmw3901Emu_Transfer(&s_emu, p_write, p_read, size);
}

static void _evtRead(PifPmw3901 *p_owner, BOOL result, const PifPmw3901Motion *p_motion)
{
    (void)p_owner;
    s_reads++;
    s_result = result;
    s_motion = *p_motion;
}

static BOOL _begin(void)
{
    pmw3901Emu_Reset(&s_emu);
    s_reads = 0;
    s_result = FALSE;
    memset(&s_motion, 0, sizeof(s_motion));
    return pifPmw3901_Init(&s_flow, PIF_ID_AUTO, &s_port, FLOW_CS);
}

static void _testInitParams(void)
{
    PifPmw3901 flow;

    pmw3901Emu_Reset(&s_emu);
    CHECK(!pifPmw3901_Init(NULL, PIF_ID_AUTO, &s_port, FLOW_CS));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK(!pifPmw3901_Init(&flow, PIF_ID_AUTO, NULL, FLOW_CS));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
}

static void _testDetect(void)
{
    pmw3901Emu_Reset(&s_emu);
    CHECK(pifPmw3901_Detect(&s_port, FLOW_CS));

    // The probe only reads: a chip select that turns out to hold something else is left as it was found.
    CHECK_EQ(s_emu.writes, 0);
    CHECK_EQ(s_emu.resets, 0);

    // One chip select, and the address of it was the product ID with bit 7 clear.
    CHECK_EQ(s_emu.selects, 1);
    CHECK_EQ(s_emu.addr, PMW3901_REG_PRODUCT_ID);
    CHECK(!s_emu.writing);

    s_emu.reg[PMW3901_REG_PRODUCT_ID] = 0x17;
    CHECK(!pifPmw3901_Detect(&s_port, FLOW_CS));

    // Nothing of the probe stays on the port, so the device the setup adds still finds room.
    CHECK(_begin());
}

static void _testInit(void)
{
    size_t i;

    CHECK(_begin());

    // The device was reset, and the whole list went into it. A device of nothing but zeros answers 0 to the
    // second of the two reads, so this is the longer way through: the branch that tunes two registers runs.
    CHECK_EQ(s_emu.resets, 1);
    CHECK_EQ(s_emu.writes, FLOW_SETUP_WRITES + FLOW_TUNED_WRITES);

    // What the list left in the device is what it asked for. A register the list writes more than once holds
    // the last of them, so only the last write of each is checked.
    for (i = SEQ_COUNT(c_init_last); i > 0; i--) {
        const PifPmw3901Seq *p_seq = &c_init_last[i - 1];
        size_t j;
        BOOL later = FALSE;

        if (p_seq->reg == PMW3901_SEQ_WAIT) continue;
        for (j = i; j < SEQ_COUNT(c_init_last); j++) {
            if (c_init_last[j].reg == p_seq->reg) later = TRUE;
        }
        if (!later) CHECK_EQ(s_emu.reg[p_seq->reg], p_seq->value);
    }

    // The product ID and the revision were read, and the orientation the list left behind was taken from the
    // device rather than assumed.
    CHECK_EQ(s_flow._revision, 0x01);
    CHECK_EQ(s_flow._orientation, s_emu.reg[PMW3901_REG_ORIENTATION]);
    CHECK_EQ(s_flow._orientation, 0xA0);

    CHECK(s_flow._p_device);
    CHECK_EQ(s_flow._p_device->_mode, PMW3901_SPI_MODE);
    CHECK_EQ(s_flow._p_device->_hz, PMW3901_SPI_HZ);

    // The device is off the port again afterwards, so the next setup finds room for one.
    CHECK(pifPmw3901_Clear(&s_flow));
    CHECK(!s_flow._p_device);
}

static void _testInitChecksProductId(void)
{
    pmw3901Emu_Reset(&s_emu);
    s_emu.reg[PMW3901_REG_PRODUCT_ID] = 0x48;

    CHECK(!pifPmw3901_Init(&s_flow, PIF_ID_AUTO, &s_port, FLOW_CS));
    CHECK_EQ(pif_error, E_WRONG_DATA);

    // The device of a setup that failed is given back, whatever it failed on.
    CHECK(!s_flow._p_device);
    CHECK(_begin());
}

static void _testInitTransferFails(void)
{
    pmw3901Emu_Reset(&s_emu);
    s_emu.fail_in = 8;				// somewhere inside the list

    CHECK(!pifPmw3901_Init(&s_flow, PIF_ID_AUTO, &s_port, FLOW_CS));
    CHECK(!s_flow._p_device);

    // The port was given back, so a setup that goes through still can.
    CHECK(_begin());
}

static void _testInitBranches(void)
{
    int at;

    // The list writes 0x48, 0x70 and 0x71 again further down, meaning other registers of other banks, so
    // what the device holds at the end says nothing about the branches. The first write to each of them is
    // the branch's, and that is what the log is read for.

    // Bit 7 of 0x67 clear, and 0x73 not zero: the shorter way through the list.
    pmw3901Emu_Reset(&s_emu);
    s_emu.reg[0x67] = 0x00;
    s_emu.reg[0x73] = 0x05;
    CHECK(pifPmw3901_Init(&s_flow, PIF_ID_AUTO, &s_port, FLOW_CS));
    at = pmw3901Emu_FindWrite(&s_emu, 0, 0x48);
    CHECK(at >= 0);
    CHECK_EQ(s_emu.log_value[at], 0x02);
    CHECK_EQ(s_emu.writes, FLOW_SETUP_WRITES);

    // Nothing of the branch that tunes the two registers: the list's own write of 0x70 is the first of it,
    // and 0x71 is never written at all.
    CHECK_EQ(s_emu.log_value[pmw3901Emu_FindWrite(&s_emu, 0, 0x70)], 0x00);
    CHECK_EQ(pmw3901Emu_FindWrite(&s_emu, 0, 0x71), -1);
    CHECK(pifPmw3901_Clear(&s_flow));

    // Bit 7 set, and 0x73 zero: the other write, and the branch that works two registers out of what the
    // device reads at and writes them back.
    pmw3901Emu_Reset(&s_emu);
    s_emu.reg[0x67] = 0x80;
    s_emu.reg[0x73] = 0x00;
    s_emu.reg[0x70] = 20;
    s_emu.reg[0x71] = 100;
    CHECK(pifPmw3901_Init(&s_flow, PIF_ID_AUTO, &s_port, FLOW_CS));
    at = pmw3901Emu_FindWrite(&s_emu, 0, 0x48);
    CHECK(at >= 0);
    CHECK_EQ(s_emu.log_value[at], 0x04);
    CHECK_EQ(s_emu.writes, FLOW_SETUP_WRITES + FLOW_TUNED_WRITES);

    // 20 is 28 or less, so 14 goes on; 34 is then over 28, so 11 more goes on after it. The second test
    // reading what the first one left is how PixArt's own sequence has it, and it is what the device is
    // tuned by: it is not a slip to put right.
    at = pmw3901Emu_FindWrite(&s_emu, 0, 0x70);
    CHECK(at >= 0);
    CHECK_EQ(s_emu.log_value[at], 20 + 14 + 11);
    at = pmw3901Emu_FindWrite(&s_emu, 0, 0x71);
    CHECK(at >= 0);
    CHECK_EQ(s_emu.log_value[at], (100 * 45) / 100);
    CHECK(pifPmw3901_Clear(&s_flow));

    // The same branch with a value that is over 28 to begin with: the first test does not fire, only the
    // second, and the ceiling of 0x3F holds whatever comes of it.
    pmw3901Emu_Reset(&s_emu);
    s_emu.reg[0x73] = 0x00;
    s_emu.reg[0x70] = 60;
    s_emu.reg[0x71] = 200;
    CHECK(pifPmw3901_Init(&s_flow, PIF_ID_AUTO, &s_port, FLOW_CS));
    at = pmw3901Emu_FindWrite(&s_emu, 0, 0x70);
    CHECK(at >= 0);
    CHECK_EQ(s_emu.log_value[at], 0x3F);
    at = pmw3901Emu_FindWrite(&s_emu, 0, 0x71);
    CHECK(at >= 0);
    CHECK_EQ(s_emu.log_value[at], (200 * 45) / 100);
    CHECK(pifPmw3901_Clear(&s_flow));
}

static void _testRegisterAccess(void)
{
    uint8_t data;

    CHECK(_begin());

    // A write is the address with bit 7 set and the byte behind it, in one chip select.
    s_emu.selects = 0;
    CHECK(pifPmw3901_WriteRegister(&s_flow, 0x12, 0x34));
    CHECK_EQ(s_emu.selects, 1);
    CHECK(s_emu.writing);
    CHECK_EQ(s_emu.last_write_reg, 0x12);
    CHECK_EQ(s_emu.last_write_value, 0x34);
    CHECK_EQ(s_emu.reg[0x12], 0x34);

    // A read is the address with bit 7 clear, and the byte comes back behind it.
    s_emu.selects = 0;
    CHECK(pifPmw3901_ReadRegister(&s_flow, 0x12, &data));
    CHECK_EQ(s_emu.selects, 1);
    CHECK(!s_emu.writing);
    CHECK_EQ(data, 0x34);

    // Bit 7 is not part of an address: it is what says which way the data goes.
    CHECK(!pifPmw3901_WriteRegister(&s_flow, 0x92, 0x34));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK(!pifPmw3901_ReadRegister(&s_flow, 0x92, &data));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK(!pifPmw3901_ReadRegister(&s_flow, 0x12, NULL));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
}

static void _testOrientation(void)
{
    CHECK(_begin());

    CHECK(pifPmw3901_SetOrientation(&s_flow, PMW3901_ORIENTATION_NONE));
    CHECK_EQ(s_emu.reg[PMW3901_REG_ORIENTATION], 0x00);
    CHECK_EQ(s_flow._orientation, 0x00);

    CHECK(pifPmw3901_SetOrientation(&s_flow, PMW3901_ORIENTATION_SWAP_XY | PMW3901_ORIENTATION_INVERT_Y));
    CHECK_EQ(s_emu.reg[PMW3901_REG_ORIENTATION], 0xC0);
    CHECK_EQ(s_flow._orientation, 0xC0);

    // Nothing else lives in that register.
    CHECK(!pifPmw3901_SetOrientation(&s_flow, 0x01));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK_EQ(s_emu.reg[PMW3901_REG_ORIENTATION], 0xC0);
}

static void _testReadMotion(void)
{
    PifPmw3901Motion motion;

    CHECK(_begin());

    // The two deltas come back low byte first and are signed.
    pmw3901Emu_SetMotion(&s_emu, TRUE, -250, 1000, 0x40, 0x0A);
    s_emu.selects = 0;
    CHECK(pifPmw3901_ReadMotion(&s_flow, &motion));
    CHECK_EQ(s_emu.selects, 1);				// one chip select for the whole burst
    CHECK_EQ(s_emu.bursts, 1);
    CHECK_EQ(motion.delta_x, -250);
    CHECK_EQ(motion.delta_y, 1000);
    CHECK_EQ(motion.squal, 0x40);
    CHECK_EQ(motion.shutter_upper, 0x0A);
    CHECK_EQ(motion.shutter_lower, 0x5E);
    CHECK_EQ(motion.raw_sum, 0x40);
    CHECK_EQ(motion.raw_max, 0x80);
    CHECK_EQ(motion.raw_min, 0x10);
    CHECK(motion.motion);
    CHECK(motion.valid);

    // The reading is kept on the instance as well as handed over.
    CHECK_EQ(s_flow._motion.delta_x, -250);

    // Reading it emptied the device, so the next one is movement of nothing: no movement waiting and counts
    // of 0. It is still a reading -- the surface standing still -- and motion is what says so. (The emulator
    // blanks the whole burst, so the squal and the shutter come back 0 too, which the worth-having rule reads
    // as a shutter that is not wide open.)
    CHECK(pifPmw3901_ReadMotion(&s_flow, &motion));
    CHECK_EQ(motion.delta_x, 0);
    CHECK_EQ(motion.delta_y, 0);
    CHECK(!motion.motion);
    CHECK(motion.valid);

    CHECK(!pifPmw3901_ReadMotion(NULL, &motion));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
}

static void _testMotionIsWorthHaving(void)
{
    PifPmw3901Motion motion;

    CHECK(_begin());

    // Few features with the shutter wide open: a surface the device cannot see.
    pmw3901Emu_SetMotion(&s_emu, TRUE, 5, 5, PIF_PMW3901_SQUAL_MIN - 1, PIF_PMW3901_SHUTTER_UPPER_MAX);
    CHECK(pifPmw3901_ReadMotion(&s_flow, &motion));
    CHECK(motion.motion);
    CHECK(!motion.valid);

    // Few features but the shutter is not wide open: the device is seeing something.
    pmw3901Emu_SetMotion(&s_emu, TRUE, 5, 5, PIF_PMW3901_SQUAL_MIN - 1, PIF_PMW3901_SHUTTER_UPPER_MAX - 1);
    CHECK(pifPmw3901_ReadMotion(&s_flow, &motion));
    CHECK(motion.valid);

    // The shutter wide open but features enough to go on.
    pmw3901Emu_SetMotion(&s_emu, TRUE, 5, 5, PIF_PMW3901_SQUAL_MIN, PIF_PMW3901_SHUTTER_UPPER_MAX);
    CHECK(pifPmw3901_ReadMotion(&s_flow, &motion));
    CHECK(motion.valid);

    // No movement waiting, over a surface the device can see: a reading of the surface standing still, which
    // is worth as much as any other. The counts are whatever the device left there and the caller reads them
    // as it reads any reading; motion is what says no movement was waiting.
    pmw3901Emu_SetMotion(&s_emu, FALSE, 5, 5, 0x60, 0x08);
    CHECK(pifPmw3901_ReadMotion(&s_flow, &motion));
    CHECK(!motion.motion);
    CHECK(motion.valid);

    // And no movement waiting over a surface it cannot see is still worth nothing: the judgement is of the
    // surface and of nothing else.
    pmw3901Emu_SetMotion(&s_emu, FALSE, 5, 5, PIF_PMW3901_SQUAL_MIN - 1, PIF_PMW3901_SHUTTER_UPPER_MAX);
    CHECK(pifPmw3901_ReadMotion(&s_flow, &motion));
    CHECK(!motion.motion);
    CHECK(!motion.valid);
}

static void _testReadingTask(void)
{
    CHECK(_begin());
    CHECK(pifPmw3901_AttachTaskForReading(&s_flow, PIF_ID_AUTO, 10, _evtRead, TRUE, NULL));
    CHECK(s_flow._p_task);

    // A reading of no movement is a reading too: the surface standing still is worth saying.
    CHECK_EQ(_doTask(s_flow._p_task), 0);
    CHECK_EQ(s_reads, 1);
    CHECK(s_result);
    CHECK(!s_motion.motion);

    pmw3901Emu_SetMotion(&s_emu, TRUE, 12, -34, 0x55, 0x03);
    CHECK_EQ(_doTask(s_flow._p_task), 0);
    CHECK_EQ(s_reads, 2);
    CHECK(s_result);
    CHECK_EQ(s_motion.delta_x, 12);
    CHECK_EQ(s_motion.delta_y, -34);
    CHECK(s_motion.valid);

    // A reading that failed is reported rather than dropped, and the device is left alone for a while.
    s_emu.fail_in = 0;
    CHECK_EQ(_doTask(s_flow._p_task), PIF_PMW3901_RETRY_DELAY_US);
    CHECK_EQ(s_reads, 3);
    CHECK(!s_result);
    s_emu.fail_in = -1;

    // The reading handed over by a failure is the one before it.
    CHECK_EQ(s_motion.delta_x, 12);

    // The interrupt of the MOTION pin brings the task forward rather than reading anything itself.
    pmw3901Emu_SetMotion(&s_emu, TRUE, 1, 1, 0x55, 0x03);
    s_emu.bursts = 0;
    pifPmw3901_sigReceiveMotion(&s_flow);
    CHECK_EQ(s_emu.bursts, 0);
    CHECK_EQ(s_reads, 3);
}

static void _testAttachParams(void)
{
    CHECK(_begin());
    CHECK(!pifPmw3901_AttachTaskForReading(&s_flow, PIF_ID_AUTO, 0, _evtRead, TRUE, NULL));
    CHECK_EQ(pif_error, E_INVALID_PARAM);
    CHECK(!pifPmw3901_AttachTaskForReading(NULL, PIF_ID_AUTO, 10, _evtRead, TRUE, NULL));
    CHECK_EQ(pif_error, E_INVALID_PARAM);

    // Nothing to bring forward without a task, and saying so costs nothing.
    pifPmw3901_Clear(&s_flow);
    pifPmw3901_sigReceiveMotion(&s_flow);
}


static const struct
{
    void (*run)(void);
    const char *p_name;
} s_tests[] = {
    { _testInitParams, "init parameters" },
    { _testDetect, "detect leaves the chip as it found it" },
    { _testInit, "init" },
    { _testInitChecksProductId, "init checks the product ID" },
    { _testInitTransferFails, "a transfer of the setup fails" },
    { _testInitBranches, "both branches of the setup list" },
    { _testRegisterAccess, "a register read and a register write" },
    { _testOrientation, "orientation" },
    { _testReadMotion, "reading a motion burst" },
    { _testMotionIsWorthHaving, "what makes a reading worth having" },
    { _testReadingTask, "reading by task" },
    { _testAttachParams, "task parameters" },
};


static BOOL _portSetup(void)
{
    // One task for the reading task of the driver.
    return pifTaskManager_Init(1, 0);
}

int main(void)
{
    int failed = 0;
    size_t t;

    if (!pif_Init(_timer1us, _portSetup, NULL)) {
        printf("pif_pmw3901: setup failed (%d)\n", pif_error);
        return 1;
    }
    if (!pifSpiPort_Init(&s_port, PIF_ID_AUTO, 1)) {
        printf("pif_pmw3901: port failed (%d)\n", pif_error);
        return 1;
    }
    s_port.act_select = _actSelect;
    s_port.act_transfer = _actTransfer;

    printf("pif_pmw3901\n");
    for (t = 0; t < sizeof(s_tests) / sizeof(s_tests[0]); t++) {
        s_failed = FALSE;
        (*s_tests[t].run)();
        // A test that gave up in the middle left its device on the port, which only takes one, and a task
        // it gave back is only collected by a pass of the loop.
        pifPmw3901_Clear(&s_flow);
        pifTaskManager_Loop();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", s_tests[t].p_name);
        if (s_failed) failed++;
    }
    pifSpiPort_Clear(&s_port);
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
