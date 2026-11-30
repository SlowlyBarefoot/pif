// SPDX-License-Identifier: BSD-3-Clause
#include "core/pif_ring_record.h"

#include <string.h>


// A record never crosses the end of the buffer, so neither the head nor the tail ever moves on by more than
// what is left to that end: a comparison does what a division would. A Cortex-M0 has no division, and the
// producers run with the interrupts masked.
static uint32_t _advance(PifRingRecord *p_owner, uint32_t pos, uint32_t step)
{
	pos += step;
	return pos >= p_owner->_size ? pos - p_owner->_size : pos;
}

// Room the open record has to grow at the head without wrapping, the gap to the tail kept.
static uint32_t _roomAtHead(PifRingRecord *p_owner)
{
	uint32_t head = p_owner->_head, tail = p_owner->_tail;

	if (head >= tail) return p_owner->_size - head - (tail == 0 ? 1 : 0);
	return tail - head - 1;
}

// Finds room for size bytes. Returns the offset, or -1. One gap always stays between the head and the tail, so
// a full ring never looks empty. A record that may grow to want bytes starts at 0 when it would reach the end
// of the buffer before that, and fits at 0, since it cannot grow across the end.
static int32_t _reserve(PifRingRecord *p_owner, uint32_t size, uint32_t want)
{
	uint32_t head = p_owner->_head, tail = p_owner->_tail;
	BOOL fits;

	if (head >= tail) {
		fits = p_owner->_size - head >= size && !(head + size == p_owner->_size && tail == 0);
		if (fits && p_owner->_size - head >= want) return (int32_t)head;
		if (size < tail) {
			p_owner->__p_buffer[head] = PIF_RING_RECORD_PAD;
			return 0;
		}
		return fits ? (int32_t)head : -1;
	}
	return tail - head > size ? (int32_t)head : -1;
}

BOOL pifRingRecord_Init(PifRingRecord *p_owner, uint8_t *p_buffer, uint32_t size,
		PifActRingRecordSize act_size, uint8_t align)
{
	if (!p_owner || !p_buffer || !act_size || (align != 1 && align != 4)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	size &= ~((uint32_t)align - 1);

	// The pointer goes through size_t and not uintptr_t: C99 leaves uintptr_t optional and a bare metal
	// toolchain may not have it in its stdint.h, while size_t is always there. Only the low bits are
	// wanted anyway, which such a conversion keeps.
	if (((size_t)p_buffer & (size_t)(align - 1)) || size < PIF_RING_RECORD_SIZE_MIN) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	memset(p_owner, 0, sizeof(PifRingRecord));
	p_owner->_size = size;
	p_owner->__p_buffer = p_buffer;
	p_owner->__act_size = act_size;
	p_owner->__open = -1;
	return TRUE;
}

void pifRingRecord_Clear(PifRingRecord *p_owner)
{
	p_owner->_head = p_owner->_tail = 0;
	p_owner->__open = -1;
}

int32_t pifRingRecord_Put(PifRingRecord *p_owner, uint32_t size, uint32_t want, const void *p_head,
		uint8_t head_size, const void *p_a, uint16_t a_size, const void *p_b, uint16_t b_size)
{
	int32_t pos = _reserve(p_owner, size, want);
	uint8_t *p;

	if (pos < 0) return -1;
	p = p_owner->__p_buffer + pos;
	memcpy(p, p_head, head_size);
	if (a_size) memcpy(p + head_size, p_a, a_size);
	if (b_size) memcpy(p + head_size + a_size, p_b, b_size);
	p_owner->_head = _advance(p_owner, (uint32_t)pos, size);
	p_owner->__open = -1;			// a record put after the open one closes it
	return pos;
}

BOOL pifRingRecord_Account(PifRingRecord *p_owner, BOOL ok)
{
	uint32_t fill = pifRingRecord_GetFillSize(p_owner);

	if (!ok) p_owner->_lost++;
	if (fill > p_owner->_peak) p_owner->_peak = fill;
	return fill * 2 >= p_owner->_size;
}

void pifRingRecord_SetOpen(PifRingRecord *p_owner, int32_t pos)
{
	p_owner->__open = pos;
}

uint8_t *pifRingRecord_GetOpen(PifRingRecord *p_owner)
{
	uint8_t *p;

	if (p_owner->__open < 0) return NULL;
	p = p_owner->__p_buffer + p_owner->__open;
	// Only a record that ends right at the head may grow: anything else would run into the record after it.
	if ((uint32_t)p_owner->__open + (*p_owner->__act_size)(p) != p_owner->_head) return NULL;
	return p;
}

uint32_t pifRingRecord_Append(PifRingRecord *p_owner, const uint8_t *p_data, uint32_t size)
{
	uint32_t room = _roomAtHead(p_owner);

	if (size > room) size = room;
	if (size) {
		memcpy(p_owner->__p_buffer + p_owner->_head, p_data, size);
		p_owner->_head = _advance(p_owner, p_owner->_head, size);
	}
	return size;
}

BOOL pifRingRecord_IsOpen(PifRingRecord *p_owner, const uint8_t *p_record)
{
	return p_owner->__open >= 0 && p_owner->__p_buffer + p_owner->__open == p_record;
}

void pifRingRecord_Close(PifRingRecord *p_owner)
{
	p_owner->__open = -1;
}

const uint8_t *pifRingRecord_Peek(PifRingRecord *p_owner)
{
	while (p_owner->_tail != p_owner->_head) {
		if (p_owner->__p_buffer[p_owner->_tail] != PIF_RING_RECORD_PAD) {
			return p_owner->__p_buffer + p_owner->_tail;
		}
		if (!p_owner->_tail) break;		// a filler never sits at the start of the buffer
		p_owner->_tail = 0;
	}
	return NULL;
}

void pifRingRecord_Pop(PifRingRecord *p_owner)
{
	const uint8_t *p = p_owner->__p_buffer + p_owner->_tail;

	p_owner->_tail = _advance(p_owner, p_owner->_tail, (*p_owner->__act_size)(p));
}

uint32_t pifRingRecord_GetFillSize(PifRingRecord *p_owner)
{
	uint32_t head = p_owner->_head, tail = p_owner->_tail;

	return head >= tail ? head - tail : head + p_owner->_size - tail;
}

void pifRingRecord_Rewind(PifRingRecord *p_owner, uint32_t head)
{
	p_owner->_head = head;
	p_owner->__open = -1;
}
