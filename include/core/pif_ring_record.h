// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_ring_record.h
 * @brief Ring of variable length records for one writer and one reader.
 *
 * Which ring: this one for items of differing length that each say how long they are, pif_ring_buffer for a
 * stream of bytes with no item boundaries, pif_ring_data for items that all have one size.
 *
 * It is the third of the rings of pif, by what one holds. Take it where producers put
 * items of differing length, in an interrupt or in any task, and a task reads them out later: log frames,
 * captured packets, sampled records.
 *
 * It is not a byte ring. A record goes in whole and comes out whole, at a pointer into the buffer, so the
 * reader hands its values to an encoder, or the whole record to a driver, where they lie and copies nothing.
 * To keep that promise a record never wraps around the end of the buffer. When it does not fit there, a filler
 * record whose first byte is PIF_RING_RECORD_PAD (0) marks the rest of the buffer as unused and the record
 * starts at offset 0, so the first byte of a real record is never 0 -- a kind or a tag of 1 up, or a sync byte
 * such as 0xFF, answers for that. One gap always stays between the head and the tail, so a full ring never
 * looks empty. The filler is what a ring of records costs over a ring of bytes: half a record per turn, on
 * average.
 *
 * The owner knows what a record looks like, so it hands over act_size, which reads a record's whole length
 * from its first bytes.
 *
 *     static uint32_t _recordSize(const uint8_t *p) { return HEAD_SIZE + p[3]; }
 *     ...
 *     pifRingRecord_Init(&ring, buffer, sizeof(buffer), _recordSize, 1);
 *     pos = pifRingRecord_Put(&ring, HEAD_SIZE + length, 0, head, HEAD_SIZE, p_data, length, NULL, 0);
 *     if (pifRingRecord_Account(&ring, pos >= 0) && p_task) pifTask_SetTrigger(p_task, 0);
 *     ...
 *     while ((p = pifRingRecord_Peek(&ring)) != NULL) {
 *         if (!_send(p, _recordSize(p))) break;    // no room downstream: it waits where it lies
 *         pifRingRecord_Pop(&ring);
 *     }
 *
 * The newest record may stay open: pifRingRecord_SetOpen() marks it, and bytes that follow join it in place
 * with pifRingRecord_Append() while it ends right at the head. That is how one record comes to hold about one
 * packet of a byte stream whose packet boundaries nothing announces. Any other record put after it closes it.
 *
 * The ring holds no lock of its own. A writer that can be interrupted by another writer, or a reader that
 * moves the tail while a writer runs, takes the lock it already has -- pif_act_irq_disable, or the lock of
 * the owner -- around the calls. It counts what found no room in _lost, and leaves to the owner what that
 * means and what to say about it. It divides nowhere, so a Cortex-M0 pays no more for it than for a hand
 * written ring.
 */
#ifndef PIF_RING_RECORD_H
#define PIF_RING_RECORD_H


#include "core/pif.h"


#define PIF_RING_RECORD_PAD		0	///< First byte of the filler at the end of the buffer; no kind may be 0

#define PIF_RING_RECORD_SIZE_MIN	64	///< Smallest buffer a ring takes


/**
 * @brief Whole length of the record that begins at p_record, its head and everything that belongs to it.
 *        It never sees a filler record.
 */
typedef uint32_t (*PifActRingRecordSize)(const uint8_t *p_record);


/**
 * @struct StPifRingRecord
 * @brief Ring of variable length records. It holds nothing of what the records mean: what is lost is counted
 *        here, but putting the loss in the log is the owner's, and so is the task and how often it runs.
 */
typedef struct StPifRingRecord
{
	// Read-only Member Variable
	uint32_t _size;					///< Bytes of the buffer, rounded down to the alignment
	uint32_t _lost;					///< Records that found no room
	uint32_t _peak;					///< Most bytes the ring has held
	volatile uint32_t _head;		///< Where the next record goes, moved by the producers
	volatile uint32_t _tail;		///< Next record to read, moved by the consumer

	// Private Member Variable
	uint8_t *__p_buffer;
	int32_t __open;					///< Offset of the record more bytes may join, or -1
	PifActRingRecordSize __act_size;
} PifRingRecord;


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Sets up a ring on a buffer of the owner.
 * @param size Bytes of p_buffer, PIF_RING_RECORD_SIZE_MIN or more. It is rounded down to a multiple of align.
 * @param act_size Whole length of a record, see PifActRingRecordSize.
 * @param align 1, or 4 where the consumer reads values of a record where they lie. p_buffer must be aligned
 *        that far.
 * @return TRUE on success, otherwise FALSE with pif_error set.
 */
BOOL pifRingRecord_Init(PifRingRecord *p_owner, uint8_t *p_buffer, uint32_t size,
		PifActRingRecordSize act_size, uint8_t align);

/** @brief Throws away what is in the ring. The counters stay. */
void pifRingRecord_Clear(PifRingRecord *p_owner);

/**
 * @brief Puts one record together from up to three pieces. Called inside the lock of the owner.
 * @param size Whole length of the record, which may be more than the pieces: the rest is padding.
 * @param want Bytes the record may grow to with pifRingRecord_Append(). It then starts at 0 rather than
 *        where it would run into the end of the buffer. 0 for a record that cannot grow.
 * @return Offset of the record, or -1 when there is no room for it.
 */
int32_t pifRingRecord_Put(PifRingRecord *p_owner, uint32_t size, uint32_t want, const void *p_head,
		uint8_t head_size, const void *p_a, uint16_t a_size, const void *p_b, uint16_t b_size);

/**
 * @brief Counts the record that was just put or lost and keeps the peak. Called inside the lock of the owner.
 * @param ok FALSE when the record found no room, which _lost counts. Reporting it is the owner's.
 * @return TRUE once the ring is half full, which an owner takes as the moment to release its task.
 */
BOOL pifRingRecord_Account(PifRingRecord *p_owner, BOOL ok);

/** @brief Marks the record at pos as the one more bytes may join. */
void pifRingRecord_SetOpen(PifRingRecord *p_owner, int32_t pos);

/** @brief The open record, or NULL when there is none or it no longer ends at the head. */
uint8_t *pifRingRecord_GetOpen(PifRingRecord *p_owner);

/**
 * @brief Adds bytes to the end of the open record, in place.
 * @return Bytes taken, which is less than size when the room to the end of the buffer or to the tail runs out.
 *         The owner adds them to the length in the head of the record itself.
 */
uint32_t pifRingRecord_Append(PifRingRecord *p_owner, const uint8_t *p_data, uint32_t size);

/** @brief TRUE while p_record is the open one. */
BOOL pifRingRecord_IsOpen(PifRingRecord *p_owner, const uint8_t *p_record);

/** @brief Closes the open record: nothing joins it any more. */
void pifRingRecord_Close(PifRingRecord *p_owner);

/**
 * @brief The record at the tail, where it lies. Filler records are skipped, so the tail may move.
 * @return The record, or NULL when the ring is empty.
 */
const uint8_t *pifRingRecord_Peek(PifRingRecord *p_owner);

/**
 * @brief Frees the record at the tail, which pifRingRecord_Peek() returned. Only now may the producers
 *        write over its bytes, so the consumer calls it once it is done with them.
 */
void pifRingRecord_Pop(PifRingRecord *p_owner);

/** @brief Bytes waiting in the ring. */
uint32_t pifRingRecord_GetFillSize(PifRingRecord *p_owner);

/**
 * @brief Throws away the records written after head, which is a value of _head taken earlier. The reader
 *        must not have gone past it. Take it to undo a record whose companion then found no room, or to
 *        drop a run of records that cannot be read without what came before them.
 */
void pifRingRecord_Rewind(PifRingRecord *p_owner, uint32_t head);

#ifdef __cplusplus
}
#endif


#endif	// PIF_RING_RECORD_H
