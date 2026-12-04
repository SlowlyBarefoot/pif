// SPDX-License-Identifier: BSD-3-Clause
#include "ui/pif_menu_text.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>


// A row and the NUL after it. Every row is the full width, so the NUL always sits in the same place.
#define STRIDE(P)		((uint16_t)(P)->_cols + 1)


static char* _row(PifMenuText *p_owner, uint8_t row)
{
	return p_owner->__p_text + (uint16_t)row * STRIDE(p_owner);
}

static char* _shown(PifMenuText *p_owner, uint8_t row)
{
	return p_owner->__p_shown + (uint16_t)row * STRIDE(p_owner);
}

// Fills out whatever was written to the full width and closes it. A short line then wipes what a longer one
// left behind, which is what keeps a display from having to be cleared before it is written.
static void _pad(PifMenuText *p_owner, char *p_line)
{
	uint8_t i = (uint8_t)strlen(p_line);

	while (i < p_owner->_cols) p_line[i++] = ' ';
	p_line[p_owner->_cols] = 0;
}

BOOL pifMenuText_Init(PifMenuText *p_owner, PifId id, uint8_t rows, uint8_t cols)
{
	uint16_t stride;

	if (!p_owner || !rows || !cols) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifMenuText));
	p_owner->_rows = rows;
	p_owner->_cols = cols;
	stride = STRIDE(p_owner);

	// One block for all four: they live and die together, and a single allocation is one way to fail
	// instead of four.
	p_owner->__p_text = calloc((size_t)rows, (size_t)stride * 2 + 2);
	if (!p_owner->__p_text) {
		pif_error = E_OUT_OF_HEAP;
		return FALSE;
	}
	p_owner->__p_shown = p_owner->__p_text + (uint16_t)rows * stride;
	p_owner->__p_attr = (uint8_t *)(p_owner->__p_shown + (uint16_t)rows * stride);
	p_owner->__p_shown_attr = p_owner->__p_attr + rows;

	if (id == PIF_ID_AUTO) id = pif_id++;
	p_owner->_id = id;

	// The rows start blank and nothing is shown of them, so the first round writes the display in full.
	pifMenuText_Blank(p_owner);
	return TRUE;
}

void pifMenuText_Clear(PifMenuText *p_owner)
{
	if (!p_owner || !p_owner->__p_text) return;

	free(p_owner->__p_text);
	p_owner->__p_text = NULL;
	p_owner->__p_shown = NULL;
	p_owner->__p_attr = NULL;
	p_owner->__p_shown_attr = NULL;
}

void pifMenuText_Blank(PifMenuText *p_owner)
{
	uint8_t row;

	if (!p_owner || !p_owner->__p_text) return;

	for (row = 0; row < p_owner->_rows; row++) {
		_row(p_owner, row)[0] = 0;
		_pad(p_owner, _row(p_owner, row));
	}
	memset(p_owner->__p_attr, 0, p_owner->_rows);
}

void pifMenuText_Line(PifMenuText *p_owner, uint8_t row, const char *p_text)
{
	char *p_line;
	uint8_t i;

	if (!p_owner || !p_owner->__p_text || row >= p_owner->_rows) return;

	p_line = _row(p_owner, row);
	for (i = 0; p_text && i < p_owner->_cols && p_text[i]; i++) p_line[i] = p_text[i];
	p_line[i] = 0;
	_pad(p_owner, p_line);
}

void pifMenuText_PrintFormat(PifMenuText *p_owner, uint8_t row, va_list *p_args, const char *p_format)
{
	char *p_line;

	if (!p_owner || !p_owner->__p_text || row >= p_owner->_rows) return;

	// Straight into the row: it is already the right size, and a product on a small machine has better uses
	// for the stack than a second copy of a line it is about to throw away.
	p_line = _row(p_owner, row);
	pif_PrintFormat(p_line, STRIDE(p_owner), p_args, p_format);
	_pad(p_owner, p_line);
}

void pifMenuText_Printf(PifMenuText *p_owner, uint8_t row, const char *p_format, ...)
{
	va_list args;

	va_start(args, p_format);
	pifMenuText_PrintFormat(p_owner, row, &args, p_format);
	va_end(args);
}

void pifMenuText_SetAttr(PifMenuText *p_owner, uint8_t row, uint8_t attr)
{
	if (!p_owner || !p_owner->__p_text || row >= p_owner->_rows) return;

	p_owner->__p_attr[row] = attr;
}

const char* pifMenuText_Row(PifMenuText *p_owner, uint8_t row)
{
	if (!p_owner || !p_owner->__p_text || row >= p_owner->_rows) return "";

	return _row(p_owner, row);
}

uint8_t pifMenuText_Attr(PifMenuText *p_owner, uint8_t row)
{
	if (!p_owner || !p_owner->__p_text || row >= p_owner->_rows) return 0;

	return p_owner->__p_attr[row];
}

BOOL pifMenuText_IsChanged(PifMenuText *p_owner, uint8_t row)
{
	if (!p_owner || !p_owner->__p_text || row >= p_owner->_rows) return FALSE;

	if (p_owner->__p_attr[row] != p_owner->__p_shown_attr[row]) return TRUE;
	return strcmp(_row(p_owner, row), _shown(p_owner, row)) != 0;
}

void pifMenuText_Accept(PifMenuText *p_owner, uint8_t row)
{
	if (!p_owner || !p_owner->__p_text || row >= p_owner->_rows) return;

	memcpy(_shown(p_owner, row), _row(p_owner, row), STRIDE(p_owner));
	p_owner->__p_shown_attr[row] = p_owner->__p_attr[row];
}

void pifMenuText_Repaint(PifMenuText *p_owner)
{
	if (!p_owner || !p_owner->__p_text) return;

	// Blank is not the same as unknown: a row of spaces is something a screen may well be showing. The
	// shown rows are emptied instead, which no row of the full width can be.
	memset(p_owner->__p_shown, 0, (size_t)p_owner->_rows * STRIDE(p_owner));
	memset(p_owner->__p_shown_attr, 0xFF, p_owner->_rows);
}
