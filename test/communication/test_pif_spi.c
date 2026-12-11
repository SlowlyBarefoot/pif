// SPDX-License-Identifier: BSD-3-Clause
// pif_spi, the bus under both kinds of device: who holds the port and who is refused, what the chip select
// does and when it does not move, and when the clock of a device reaches the wire. The devices here are all
// of SDT_BUS; the register model over an SDT_REG device is in test_pif_device_reg. The bus is a log of
// everything the port was asked to do, so a test can read back the order it happened in.
#include "communication/pif_spi.h"

#include <stdio.h>
#include <string.h>


#define LOG_SIZE		64

// Works regardless of NDEBUG, and reports where the failure happened.
#define CHECK(COND) \
    do { \
        if (!(COND)) { \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #COND); \
            s_failed = TRUE; \
            return; \
        } \
    } while (0)

// What the port was asked to do, in order. One letter a call, so a whole conversation is one string.
//   'a'..'z'  chip select of that device low      'A'..'Z'  and high again
//   '0'..'9'  bytes moved, as many as the digit   '+'       10 or more
//   '~'       the bus was set up for a device     '!'       the port would not move them
static BOOL s_failed;
static BOOL s_fail_transfer;		// The port says the bytes did not move.
static BOOL s_background;			// act_start_transfer refuses the next transfer.
static BOOL s_busy;					// A transfer started in the background is still running.
static char s_log[LOG_SIZE];
static int s_log_len;
static PifSpiPort s_port;
static PifSpiDevice *s_p_one;
static PifSpiDevice *s_p_two;
static uint32_t s_hz_one, s_hz_two;
static uint8_t s_last_byte;

#define DEV_ONE		((PifContext *)1)
#define DEV_TWO		((PifContext *)2)


static void _put(char c)
{
    if (s_log_len < LOG_SIZE - 1) s_log[s_log_len++] = c;
    s_log[s_log_len] = 0;
}

static void _actSelect(PifSpiDevice *p_owner, BOOL select)
{
    char c = p_owner->_p_context == DEV_ONE ? 'a' : 'b';

    _put(select ? c : (char)(c - 'a' + 'A'));
}

static BOOL _actTransfer(PifSpiPort *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
    size_t i;

    (void)p_owner;
    if (s_fail_transfer) {
        _put('!');
        return FALSE;
    }
    _put(size < 10 ? (char)('0' + size) : '+');
    for (i = 0; i < size; i++) {
        if (p_write) s_last_byte = p_write[i];
        if (p_read) p_read[i] = (uint8_t)(0xA0 + i);
    }
    return TRUE;
}

// A port with a DMA: it takes the block and ends it when the test says so.
static BOOL _actStartTransfer(PifSpiPort *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
    (void)p_owner;
    (void)p_write;
    (void)p_read;
    if (s_background) {
        _put('*');
        return FALSE;
    }
    _put(size < 10 ? (char)('0' + size) : '+');
    _put('>');
    s_busy = TRUE;
    return TRUE;
}

static BOOL _actIsBusy(PifSpiPort *p_owner)
{
    (void)p_owner;
    return s_busy;
}

static void _actSetup(PifSpiDevice *p_owner)
{
    if (p_owner->_p_context == DEV_ONE) s_hz_one = p_owner->_hz;
    else s_hz_two = p_owner->_hz;
    _put('~');
}

static BOOL _setUp(uint32_t hz_one, uint32_t hz_two)
{
    pifSpiPort_Clear(&s_port);
    if (!pifSpiPort_Init(&s_port, PIF_ID_AUTO, 2)) return FALSE;
    s_port.act_select = _actSelect;
    s_port.act_transfer = _actTransfer;
    s_port.act_setup = _actSetup;
    s_p_one = pifSpiPort_AddDevice(&s_port, PIF_ID_AUTO, hz_one, SDT_BUS, DEV_ONE);
    s_p_two = pifSpiPort_AddDevice(&s_port, PIF_ID_AUTO, hz_two, SDT_BUS, DEV_TWO);
    s_log_len = 0;
    s_log[0] = 0;
    s_hz_one = s_hz_two = 0;
    s_fail_transfer = FALSE;
    s_background = FALSE;
    s_busy = FALSE;
    return s_p_one && s_p_two;
}

static void testInit(void)
{
    CHECK(!pifSpiPort_Init(NULL, PIF_ID_AUTO, 1) && pif_error == E_INVALID_PARAM);
    CHECK(!pifSpiPort_Init(&s_port, PIF_ID_AUTO, 0) && pif_error == E_INVALID_PARAM);
    CHECK(_setUp(1000000, 2000000));
    CHECK(s_p_one->_hz == 1000000 && s_p_two->_hz == 2000000);
    CHECK(s_p_one->_p_port == &s_port && s_p_one->_p_context == DEV_ONE);
    CHECK(s_p_one->_id != s_p_two->_id);

    // One more than the port was built for.
    CHECK(!pifSpiPort_AddDevice(&s_port, PIF_ID_AUTO, 0, SDT_BUS, NULL));
}

/**
 * The shape of one conversation: take the port, select, move bytes, let go. The bus is set up for the device
 * before its chip select goes low, which is the only moment a port may stop the peripheral to change a clock.
 */
static void testOneConversation(void)
{
    uint8_t out[4] = { 1, 2, 3, 4 }, in[4];

    CHECK(_setUp(1000000, 2000000));
    CHECK(pifSpiDevice_Take(s_p_one));
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));
    CHECK(pifSpiDevice_Transfer(s_p_one, out, in, 4));
    CHECK(pifSpiDevice_Transfer(s_p_one, NULL, NULL, 2));
    pifSpiDevice_Give(s_p_one);

    CHECK(!strcmp(s_log, "~a42A"));
    CHECK(s_hz_one == 1000000);
    CHECK(s_last_byte == 4 && in[0] == 0xA0 && in[3] == 0xA3);
    CHECK(s_port.error_count == 0);
}

/**
 * Bytes with no chip select low at all, which is how an SD card is woken, and the chip select moving inside
 * one hold of the port, which is how a command and its answer are kept together.
 */
static void testSelectInsideHold(void)
{
    CHECK(_setUp(0, 0));
    CHECK(pifSpiDevice_Take(s_p_one));
    CHECK(pifSpiDevice_Transfer(s_p_one, NULL, NULL, 9));	// clocks with nothing selected
    CHECK(!strcmp(s_log, "9"));								// no setup either: this device asked for no clock

    CHECK(pifSpiDevice_Select(s_p_one, TRUE));
    CHECK(pifSpiDevice_Transfer(s_p_one, NULL, NULL, 1));
    CHECK(pifSpiDevice_Select(s_p_one, FALSE));				// the port stays held
    CHECK(pifSpiDevice_Transfer(s_p_one, NULL, NULL, 1));
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));				// and the same device opens the next one
    CHECK(pifSpiDevice_Transfer(s_p_one, NULL, NULL, 1));
    pifSpiDevice_Give(s_p_one);
    CHECK(!strcmp(s_log, "9a1A1a1A"));

    // Selecting what is already selected puts no gap in the middle of a conversation.
    s_log_len = 0; s_log[0] = 0;
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));
    CHECK(pifSpiDevice_Transfer(s_p_one, NULL, NULL, 1));
    pifSpiDevice_Give(s_p_one);
    CHECK(!strcmp(s_log, "a1A"));

    // And giving a port back twice is harmless.
    pifSpiDevice_Give(s_p_one);
    CHECK(!strcmp(s_log, "a1A"));
}

/**
 * One device at a time. While one holds the port every call of the other is refused, and nothing of it reaches
 * the wire, so a conversation cannot be cut in two.
 */
static void testHeldAgainstOther(void)
{
    uint8_t byte = 0x55;

    CHECK(_setUp(1000000, 2000000));
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));
    CHECK(pifSpiDevice_Transfer(s_p_one, &byte, NULL, 1));

    CHECK(!pifSpiDevice_Take(s_p_two) && pif_error == E_INVALID_STATE);
    CHECK(!pifSpiDevice_Select(s_p_two, TRUE) && pif_error == E_INVALID_STATE);
    CHECK(!pifSpiDevice_Select(s_p_two, FALSE) && pif_error == E_INVALID_STATE);
    CHECK(!pifSpiDevice_Transfer(s_p_two, &byte, NULL, 1) && pif_error == E_INVALID_STATE);
    pifSpiDevice_Give(s_p_two);								// not its port to give
    CHECK(!strcmp(s_log, "~a1"));							// the holder is still selected
    CHECK(s_port.error_count == 4);

    // The holder lets go, and the other one has the bus.
    pifSpiDevice_Give(s_p_one);
    CHECK(pifSpiDevice_Select(s_p_two, TRUE));
    CHECK(pifSpiDevice_Transfer(s_p_two, &byte, NULL, 1));
    pifSpiDevice_Give(s_p_two);
    CHECK(!strcmp(s_log, "~a1A~b1B"));
    CHECK(s_hz_two == 2000000);
    CHECK(s_port.error_count == 4);

    // A device may not be removed while it holds the port.
    CHECK(pifSpiDevice_Take(s_p_one));
    CHECK(!pifSpiPort_RemoveDevice(&s_port, s_p_one) && pif_error == E_INVALID_STATE);
    pifSpiDevice_Give(s_p_one);
    CHECK(pifSpiPort_RemoveDevice(&s_port, s_p_one));
    CHECK(pifSpiPort_RemoveDevice(&s_port, NULL));
}

/**
 * The bus is set up when a device takes the port and whenever its clock has changed since, and never while a
 * chip select is low. Two devices at one speed each cost one set-up per turn, not one per transfer.
 */
static void testClock(void)
{
    CHECK(_setUp(1000000, 2000000));

    CHECK(pifSpiDevice_Take(s_p_one));
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));
    CHECK(pifSpiDevice_Transfer(s_p_one, NULL, NULL, 1));
    CHECK(pifSpiDevice_Select(s_p_one, FALSE));
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));				// same settings: no second set-up
    CHECK(pifSpiDevice_Transfer(s_p_one, NULL, NULL, 1));
    pifSpiDevice_Give(s_p_one);
    CHECK(!strcmp(s_log, "~a1Aa1A"));

    // Changing the clock with the chip select high puts it on the bus at once.
    s_log_len = 0; s_log[0] = 0;
    CHECK(pifSpiDevice_Take(s_p_one));
    CHECK(pifSpiDevice_SetClock(s_p_one, 8000000));
    CHECK(s_hz_one == 8000000);
    CHECK(!strcmp(s_log, "~"));

    // Changing it mid-conversation does not, because that would cut a byte in two. It lands at the next
    // chip select.
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));
    CHECK(pifSpiDevice_SetClock(s_p_one, 4000000));
    CHECK(s_hz_one == 8000000);
    CHECK(pifSpiDevice_Transfer(s_p_one, NULL, NULL, 1));
    CHECK(!strcmp(s_log, "~a1"));
    CHECK(pifSpiDevice_Select(s_p_one, FALSE));
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));
    CHECK(s_hz_one == 4000000);
    CHECK(!strcmp(s_log, "~a1A~a"));
    pifSpiDevice_Give(s_p_one);

    // A device that asks for no clock is never set up, and leaves the bus as the last one left it.
    CHECK(_setUp(0, 2000000));
    CHECK(pifSpiDevice_Select(s_p_two, TRUE));
    pifSpiDevice_Give(s_p_two);
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));
    pifSpiDevice_Give(s_p_one);
    CHECK(!strcmp(s_log, "~bBaA"));
}

/**
 * A port the platform has not finished giving its actions to, and the calls that ask for nothing.
 */
static void testBadRequests(void)
{
    CHECK(_setUp(0, 0));
    CHECK(!pifSpiDevice_Take(NULL) && pif_error == E_INVALID_PARAM);
    CHECK(!pifSpiDevice_Transfer(NULL, NULL, NULL, 1) && pif_error == E_INVALID_PARAM);
    CHECK(!pifSpiDevice_SetClock(NULL, 1000) && pif_error == E_INVALID_PARAM);
    pifSpiDevice_Give(NULL);

    // Nothing to move is not a failure, and reaches no action.
    CHECK(pifSpiDevice_Take(s_p_one));
    CHECK(pifSpiDevice_Transfer(s_p_one, NULL, NULL, 0));
    CHECK(!strcmp(s_log, ""));
    pifSpiDevice_Give(s_p_one);

    // A transfer by a device that does not hold the port.
    CHECK(!pifSpiDevice_Transfer(s_p_one, NULL, NULL, 1) && pif_error == E_INVALID_STATE);

    s_port.act_transfer = NULL;
    CHECK(!pifSpiDevice_Take(s_p_one) && pif_error == E_INVALID_PARAM);
    s_port.act_transfer = _actTransfer;
    s_port.act_select = NULL;
    CHECK(!pifSpiDevice_Select(s_p_one, TRUE) && pif_error == E_INVALID_PARAM);
}

/**
 * A port that can tell the bytes did not move says so, and the device hears it. The chip select is left
 * where it was: what to do with a conversation that broke is for the device to say.
 */
static void testTransferRefused(void)
{
    CHECK(_setUp(0, 0));
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));
    s_fail_transfer = TRUE;
    CHECK(!pifSpiDevice_Transfer(s_p_one, NULL, NULL, 4) && pif_error == E_TRANSFER_FAILED);
    CHECK(s_port.error_count == 1);
    s_fail_transfer = FALSE;
    CHECK(pifSpiDevice_Transfer(s_p_one, NULL, NULL, 4));
    pifSpiDevice_Give(s_p_one);
    CHECK(!strcmp(s_log, "a!4A"));
}

/**
 * A transfer in the background: the device holds the port with its chip select low until the port says the
 * transfer is over, and it hears that either from the signal or from act_is_busy.
 */
static void testBackground(void)
{
    uint8_t buf[4];

    // Without act_start_transfer the bytes move at once, and the transfer is still reported once.
    CHECK(_setUp(0, 0));
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));
    CHECK(pifSpiDevice_StartTransfer(s_p_one, NULL, buf, 4));
    CHECK(pifSpiDevice_CheckTransfer(s_p_one) == STS_COMPLETE);
    CHECK(pifSpiDevice_CheckTransfer(s_p_one) == STS_IDLE);
    pifSpiDevice_Give(s_p_one);
    CHECK(!strcmp(s_log, "a4A"));

    // With one, it runs until the port signals the end. The other device is turned away meanwhile.
    CHECK(_setUp(0, 0));
    s_port.act_start_transfer = _actStartTransfer;
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));
    CHECK(pifSpiDevice_StartTransfer(s_p_one, NULL, buf, 4));
    CHECK(pifSpiDevice_CheckTransfer(s_p_one) == STS_RUN);
    CHECK(!pifSpiDevice_Take(s_p_two) && pif_error == E_INVALID_STATE);
    // Starting a second one over the first is refused too.
    CHECK(!pifSpiDevice_StartTransfer(s_p_one, NULL, buf, 4) && pif_error == E_INVALID_STATE);
    pifSpiPort_sigEndTransfer(&s_port, TRUE);
    CHECK(pifSpiDevice_CheckTransfer(s_p_one) == STS_COMPLETE);
    CHECK(pifSpiDevice_CheckTransfer(s_p_one) == STS_IDLE);
    // A signal that comes after it was reported ends nothing.
    pifSpiPort_sigEndTransfer(&s_port, FALSE);
    CHECK(pifSpiDevice_CheckTransfer(s_p_one) == STS_IDLE);
    pifSpiDevice_Give(s_p_one);
    CHECK(!strcmp(s_log, "a4>A"));

    // act_is_busy reports it for a port that cannot signal.
    CHECK(_setUp(0, 0));
    s_port.act_start_transfer = _actStartTransfer;
    s_port.act_is_busy = _actIsBusy;
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));
    CHECK(pifSpiDevice_StartTransfer(s_p_one, NULL, buf, 4));
    CHECK(pifSpiDevice_CheckTransfer(s_p_one) == STS_RUN);
    s_busy = FALSE;
    CHECK(pifSpiDevice_CheckTransfer(s_p_one) == STS_COMPLETE);
    pifSpiDevice_Give(s_p_one);

    // A port that will not start one says so, and the device is left idle and still holding the port.
    CHECK(_setUp(0, 0));
    s_port.act_start_transfer = _actStartTransfer;
    s_background = TRUE;
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));
    CHECK(!pifSpiDevice_StartTransfer(s_p_one, NULL, buf, 4) && pif_error == E_TRANSFER_FAILED);
    CHECK(pifSpiDevice_CheckTransfer(s_p_one) == STS_IDLE);
    CHECK(s_port.error_count == 1);
    s_background = FALSE;
    CHECK(pifSpiDevice_StartTransfer(s_p_one, NULL, buf, 4));
    pifSpiDevice_Give(s_p_one);
    CHECK(!strcmp(s_log, "a*4>A"));

    // Giving the port back under a transfer gives the transfer up with it.
    CHECK(_setUp(0, 0));
    s_port.act_start_transfer = _actStartTransfer;
    CHECK(pifSpiDevice_Select(s_p_one, TRUE));
    CHECK(pifSpiDevice_StartTransfer(s_p_one, NULL, buf, 4));
    pifSpiDevice_Give(s_p_one);
    CHECK(pifSpiDevice_CheckTransfer(s_p_one) == STS_IDLE);
    CHECK(pifSpiDevice_Take(s_p_two));
}

typedef struct
{
    const char *p_name;
    void (*run)(void);
} TestCase;

static const TestCase s_tests[] = {
    { "init, devices", testInit },
    { "one conversation", testOneConversation },
    { "chip select inside one hold", testSelectInsideHold },
    { "one device at a time", testHeldAgainstOther },
    { "when the clock reaches the bus", testClock },
    { "bad requests", testBadRequests },
    { "a transfer the port refuses", testTransferRefused },
    { "a transfer in the background", testBackground },
};

static uint32_t _timer1us(void)
{
    return 0;
}

static BOOL _portSetup(void)
{
    return TRUE;
}

int main(void)
{
    int failed = 0;
    size_t t;

    if (!pif_Init(_timer1us, _portSetup, NULL)) {
        printf("pif_spi: setup failed (%d)\n", pif_error);
        return 1;
    }

    printf("pif_spi\n");
    for (t = 0; t < sizeof(s_tests) / sizeof(s_tests[0]); t++) {
        s_failed = FALSE;
        (*s_tests[t].run)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", s_tests[t].p_name);
        if (s_failed) failed++;
    }
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
