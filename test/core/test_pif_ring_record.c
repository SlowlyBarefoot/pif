// SPDX-License-Identifier: BSD-3-Clause
#include "core/pif_ring_record.h"

#include <stdio.h>
#include <string.h>


// Only pif_ring_record.c is linked, so the core state normally defined in pif.c lives here.
PifCore pif_core[PIF_CORE_COUNT] = { { .error = E_SUCCESS, .id = PIF_CORE_ID_FIRST(0) } };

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

// The record of this test: 0 kind (never PIF_RING_RECORD_PAD), 1 length, 2- payload.
#define HEAD_SIZE   2

static uint32_t s_buffer[16];       // 64 bytes, 4-byte aligned
static uint32_t s_wide[20];         // 80 bytes, for the sizes that do not fit the one above


static uint32_t _recordSize(const uint8_t *p)
{
    return HEAD_SIZE + p[1];
}

static uint8_t *_buffer(void)
{
    return (uint8_t *)s_buffer;
}

// Puts a record of kind and the text as its payload, placed where it may grow to want bytes.
static int32_t _put(PifRingRecord *p_ring, uint8_t kind, const char *p_text, uint32_t want)
{
    uint8_t head[HEAD_SIZE], len = (uint8_t)strlen(p_text);

    head[0] = kind;
    head[1] = len;
    return pifRingRecord_Put(p_ring, HEAD_SIZE + len, want, head, HEAD_SIZE, p_text, len, NULL, 0);
}

// Puts a record of kind whose payload is size - HEAD_SIZE bytes of filler, to take up room.
static int32_t _putOfSize(PifRingRecord *p_ring, uint8_t kind, uint32_t size)
{
    uint8_t head[HEAD_SIZE], body[64];

    head[0] = kind;
    head[1] = (uint8_t)(size - HEAD_SIZE);
    memset(body, kind, size - HEAD_SIZE);
    return pifRingRecord_Put(p_ring, size, 0, head, HEAD_SIZE, body, (uint16_t)(size - HEAD_SIZE), NULL, 0);
}

// TRUE when the record at the tail is the one expected. It does not remove it.
static BOOL _peekIs(PifRingRecord *p_ring, uint8_t kind, const char *p_text)
{
    const uint8_t *p = pifRingRecord_Peek(p_ring);
    uint8_t len = (uint8_t)strlen(p_text);

    return p && p[0] == kind && p[1] == len && !memcmp(p + HEAD_SIZE, p_text, len);
}

static void _testFifo(void)
{
    PifRingRecord ring;

    CHECK(pifRingRecord_Init(&ring, _buffer(), sizeof(s_buffer), _recordSize, 1));
    CHECK(ring._size == sizeof(s_buffer));
    CHECK(!pifRingRecord_GetFillSize(&ring) && !pifRingRecord_Peek(&ring));

    CHECK(_put(&ring, 1, "abc", 0) == 0);
    CHECK(_put(&ring, 2, "de", 0) == HEAD_SIZE + 3);
    CHECK(pifRingRecord_GetFillSize(&ring) == (HEAD_SIZE + 3) + (HEAD_SIZE + 2));

    // The records come back in the order they went in, and only Pop frees one.
    CHECK(_peekIs(&ring, 1, "abc"));
    CHECK(_peekIs(&ring, 1, "abc"));
    pifRingRecord_Pop(&ring);
    CHECK(_peekIs(&ring, 2, "de"));
    pifRingRecord_Pop(&ring);
    CHECK(!pifRingRecord_Peek(&ring) && !pifRingRecord_GetFillSize(&ring));

    // A record of no payload is still a record.
    CHECK(_put(&ring, 3, "", 0) >= 0);
    CHECK(_peekIs(&ring, 3, ""));
    pifRingRecord_Pop(&ring);
    CHECK(!pifRingRecord_Peek(&ring));
}

static void _testGapKeepsFullApartFromEmpty(void)
{
    PifRingRecord ring;

    CHECK(pifRingRecord_Init(&ring, _buffer(), sizeof(s_buffer), _recordSize, 1));

    // One byte of the buffer always stays free, so a record that would fill it exactly is refused.
    CHECK(_putOfSize(&ring, 1, sizeof(s_buffer)) < 0);
    CHECK(!pifRingRecord_GetFillSize(&ring));
    CHECK(_putOfSize(&ring, 1, sizeof(s_buffer) - 1) == 0);
    CHECK(pifRingRecord_GetFillSize(&ring) == sizeof(s_buffer) - 1);
    CHECK(pifRingRecord_Peek(&ring));                   // full, and it does not look empty
    CHECK(_put(&ring, 2, "", 0) < 0);
    pifRingRecord_Pop(&ring);
    CHECK(!pifRingRecord_Peek(&ring));
}

static void _testFiller(void)
{
    PifRingRecord ring;
    const uint8_t *p;
    int i;

    CHECK(pifRingRecord_Init(&ring, _buffer(), sizeof(s_buffer), _recordSize, 1));

    // Six records of 10 bytes leave 4 bytes at the end of the buffer, and three of them are read.
    for (i = 0; i < 6; i++) CHECK(_putOfSize(&ring, (uint8_t)(i + 1), 10) == i * 10);
    for (i = 0; i < 3; i++) pifRingRecord_Pop(&ring);
    CHECK(ring._head == 60 && ring._tail == 30);

    // The next record does not fit in those 4 bytes, so a filler takes them and the record starts at 0.
    CHECK(_putOfSize(&ring, 7, 10) == 0);
    CHECK(ring._head == 10);
    CHECK(_buffer()[60] == PIF_RING_RECORD_PAD);
    CHECK(pifRingRecord_GetFillSize(&ring) == 44);      // the filler is held too, until the tail passes it

    // The reader walks over the filler without seeing it.
    for (i = 0; i < 3; i++) {
        p = pifRingRecord_Peek(&ring);
        CHECK(p && p[0] == (uint8_t)(i + 4));
        pifRingRecord_Pop(&ring);
    }
    CHECK(ring._tail == 60);
    p = pifRingRecord_Peek(&ring);
    CHECK(p && p[0] == 7 && p[1] == 8);
    CHECK(ring._tail == 0);                             // Peek moved the tail over the filler
    pifRingRecord_Pop(&ring);
    CHECK(!pifRingRecord_Peek(&ring) && !pifRingRecord_GetFillSize(&ring));
}

static void _testOpenRecord(void)
{
    PifRingRecord ring;
    const uint8_t *p_tail;
    uint8_t *p;
    int32_t pos;

    CHECK(pifRingRecord_Init(&ring, _buffer(), sizeof(s_buffer), _recordSize, 1));
    CHECK(!pifRingRecord_GetOpen(&ring));               // nothing is open yet

    pos = _put(&ring, 1, "ab", 0);
    CHECK(pos == 0);
    pifRingRecord_SetOpen(&ring, pos);
    p = pifRingRecord_GetOpen(&ring);
    CHECK(p && p[1] == 2);

    // Bytes that follow join the record in place: the owner adds them to its length itself.
    CHECK(pifRingRecord_Append(&ring, (const uint8_t *)"cd", 2) == 2);
    p[1] += 2;
    CHECK(ring._head == HEAD_SIZE + 4);
    CHECK(_peekIs(&ring, 1, "abcd"));
    CHECK(pifRingRecord_IsOpen(&ring, pifRingRecord_Peek(&ring)));

    // A record put after it closes it, and so does Close().
    CHECK(_put(&ring, 2, "ef", 0) == HEAD_SIZE + 4);
    CHECK(!pifRingRecord_GetOpen(&ring));
    p_tail = pifRingRecord_Peek(&ring);
    CHECK(!pifRingRecord_IsOpen(&ring, p_tail));
    pifRingRecord_SetOpen(&ring, 0);
    CHECK(pifRingRecord_IsOpen(&ring, p_tail));
    CHECK(!pifRingRecord_GetOpen(&ring));               // open, but no longer the record at the head
    pifRingRecord_Close(&ring);
    CHECK(!pifRingRecord_IsOpen(&ring, p_tail));
}

static void _testOpenRecordStartsWhereItCanGrow(void)
{
    PifRingRecord ring;
    int i;

    CHECK(pifRingRecord_Init(&ring, _buffer(), sizeof(s_buffer), _recordSize, 1));

    // Five records of 10 bytes leave 14 at the end, and two of them are read.
    for (i = 0; i < 5; i++) CHECK(_putOfSize(&ring, (uint8_t)(i + 1), 10) == i * 10);
    for (i = 0; i < 2; i++) pifRingRecord_Pop(&ring);
    CHECK(ring._head == 50 && ring._tail == 20);

    // It would fit in those 14 bytes, but not grow to 30 there, so it starts at 0 instead.
    CHECK(_put(&ring, 6, "xy", HEAD_SIZE + 28) == 0);
    CHECK(_buffer()[50] == PIF_RING_RECORD_PAD);
    CHECK(pifRingRecord_Append(&ring, (const uint8_t *)"0123456789", 10) == 10);
}

static void _testRewind(void)
{
    PifRingRecord ring;
    uint32_t head;

    CHECK(pifRingRecord_Init(&ring, _buffer(), sizeof(s_buffer), _recordSize, 1));
    CHECK(_put(&ring, 1, "keep", 0) >= 0);
    head = ring._head;
    CHECK(_put(&ring, 2, "undo", 0) >= 0);

    pifRingRecord_Rewind(&ring, head);
    CHECK(ring._head == head);
    CHECK(_peekIs(&ring, 1, "keep"));
    pifRingRecord_Pop(&ring);
    CHECK(!pifRingRecord_Peek(&ring));
    CHECK(!pifRingRecord_GetOpen(&ring));               // a rewind closes the open record too
}

static void _testAccount(void)
{
    PifRingRecord ring;
    int i;

    CHECK(pifRingRecord_Init(&ring, _buffer(), sizeof(s_buffer), _recordSize, 1));

    // Under half full it says nothing; at half it tells the owner to release its task.
    CHECK(!pifRingRecord_Account(&ring, _putOfSize(&ring, 1, 10) >= 0));
    CHECK(!pifRingRecord_Account(&ring, _putOfSize(&ring, 2, 10) >= 0));
    CHECK(!pifRingRecord_Account(&ring, _putOfSize(&ring, 3, 10) >= 0));
    CHECK(pifRingRecord_Account(&ring, _putOfSize(&ring, 4, 10) >= 0));
    CHECK(ring._peak == 40 && !ring._lost);

    // What found no room is counted, and the peak keeps the high water mark.
    for (i = 0; i < 3; i++) pifRingRecord_Account(&ring, _putOfSize(&ring, 5, 30) >= 0);
    CHECK(ring._lost == 3 && ring._peak == 40);
    while (pifRingRecord_Peek(&ring)) pifRingRecord_Pop(&ring);
    CHECK(ring._peak == 40);                            // the peak outlives the records

    // Clear empties the ring and leaves the counters alone.
    CHECK(_putOfSize(&ring, 6, 10) >= 0);
    pifRingRecord_Clear(&ring);
    CHECK(!pifRingRecord_GetFillSize(&ring) && ring._lost == 3 && ring._peak == 40);
}

static void _testAlign(void)
{
    PifRingRecord ring;
    int32_t pos;
    int i;

    // With align 4 every record starts on 4 bytes, as long as the owner rounds its sizes up to 4.
    CHECK(pifRingRecord_Init(&ring, _buffer(), sizeof(s_buffer), _recordSize, 4));
    for (i = 0; i < 4; i++) {
        pos = _putOfSize(&ring, (uint8_t)(i + 1), 12);
        CHECK(pos == i * 12 && !(pos & 3));
    }
    CHECK(ring._head == 48);

    // The size is rounded down to the alignment, and the buffer must be aligned that far.
    CHECK(pifRingRecord_Init(&ring, (uint8_t *)s_wide, sizeof(s_wide) - 13, _recordSize, 4));
    CHECK(ring._size == 64);
    pif_error = E_SUCCESS;
    CHECK(!pifRingRecord_Init(&ring, _buffer() + 1, sizeof(s_buffer) - 1, _recordSize, 4));
    CHECK(pif_error == E_INVALID_PARAM);
}

static void _testInvalidParam(void)
{
    PifRingRecord ring;

    pif_error = E_SUCCESS;
    CHECK(!pifRingRecord_Init(NULL, _buffer(), sizeof(s_buffer), _recordSize, 1));
    CHECK(pif_error == E_INVALID_PARAM);
    CHECK(!pifRingRecord_Init(&ring, NULL, sizeof(s_buffer), _recordSize, 1));
    CHECK(!pifRingRecord_Init(&ring, _buffer(), sizeof(s_buffer), NULL, 1));
    CHECK(!pifRingRecord_Init(&ring, _buffer(), sizeof(s_buffer), _recordSize, 3));
    CHECK(!pifRingRecord_Init(&ring, _buffer(), PIF_RING_RECORD_SIZE_MIN - 1, _recordSize, 1));
    CHECK(pifRingRecord_Init(&ring, _buffer(), PIF_RING_RECORD_SIZE_MIN, _recordSize, 1));
}

static const struct {
    const char *p_name;
    void (*run)(void);
} s_tests[] = {
    { "fifo", _testFifo },
    { "a full ring does not look empty", _testGapKeepsFullApartFromEmpty },
    { "filler at the end of the buffer", _testFiller },
    { "open record", _testOpenRecord },
    { "open record starts where it can grow", _testOpenRecordStartsWhereItCanGrow },
    { "rewind", _testRewind },
    { "account and clear", _testAccount },
    { "alignment", _testAlign },
    { "invalid param", _testInvalidParam },
};

int main(void)
{
    int failed = 0;
    size_t i;

    printf("pif_ring_record\n");
    for (i = 0; i < sizeof(s_tests) / sizeof(s_tests[0]); i++) {
        s_failed = FALSE;
        (*s_tests[i].run)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", s_tests[i].p_name);
        if (s_failed) failed++;
    }
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
