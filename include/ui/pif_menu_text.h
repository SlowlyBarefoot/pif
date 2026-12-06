// SPDX-License-Identifier: BSD-3-Clause
/**
 * @file pif_menu_text.h
 * @brief The screen as text, so that what draws it is not decided where it is written.
 *
 * A menu on a small display is a few rows of characters. Writing them straight at the display ties every
 * screen to one device: the product that later wants the same menu on a second display, or on the terminal
 * while the display is unplugged, has to go back through every function that draws anything.
 *
 * Here the rows are written into a buffer, and whoever shows them reads it:
 *
 *     pifMenuText_Printf(&s_text, 0, "%02u:%02u", hour, minute);
 *     pifMenuText_Line(&s_text, 1, p_name);
 *
 *     for (row = 0; row < pifMenuText_Rows(&s_text); row++) {
 *         if (!pifMenuText_IsChanged(&s_text, row)) continue;
 *         p_line = pifMenuText_Row(&s_text, row);
 *         pifPmlcdI2c_SetCursor(&g_lcd, 0, row);
 *         pifPmlcdI2c_Print(&g_lcd, p_line);
 *         if (s_echo) pifLog_Printf(LT_NONE, "%u|%s|\n", row, p_line);
 *         pifMenuText_Accept(&s_text, row);
 *     }
 *
 * **Only what changed is sent.** The buffer keeps what the display was last given beside what it should
 * show, so a screen that stands still sends nothing at all. On a bus that the product also reads its
 * sensors over, that is the difference between a display and an interruption.
 *
 * **A row is always the full width**, padded with spaces, so that a short line wipes what a longer one left
 * behind without the flicker of clearing first.
 *
 * It knows nothing of pifMenuControl, and pifMenuControl knows nothing of it: a menu may draw into it, and so may a
 * screen that is not a menu at all.
 */
#ifndef PIF_MENU_TEXT_H
#define PIF_MENU_TEXT_H


#include "core/pif.h"

#include <stdarg.h>


#define PIF_MENU_TEXT_A_INVERSE		0x01	///< Draw the row the other way round: the cursor of a list


/**
 * @class StPifMenuText
 * @brief The rows of a screen, and what the display has of them.
 */
typedef struct StPifMenuText
{
	// Public Member Variable
	PifContext *p_context;		///< The application's

	// Read-only Member Variable
	PifId _id;					///< Instance ID
	uint8_t _rows;				///< Rows of the screen
	uint8_t _cols;				///< Characters a row
	char *__p_text;				///< What it should show: rows strings of _cols characters and a NUL
	char *__p_shown;			///< What it was last given, which is what the comparing is against
	uint8_t *__p_attr;			///< How each row is to be drawn
	uint8_t *__p_shown_attr;	///< How each row was drawn
} PifMenuText;


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Sets up a screen of rows x cols characters, blank, with nothing shown of it yet.
 *
 * The first round of pifMenuText_IsChanged() therefore gives TRUE for every row: the display is written
 * once in full and only kept up afterwards.
 *
 * @param p_owner The screen.
 * @param id Instance ID. PIF_ID_AUTO takes the next free one.
 * @param rows Rows, 1 or more.
 * @param cols Characters a row, 1 or more.
 * @return TRUE on success. FALSE with E_INVALID_PARAM for a size that says nothing, or E_OUT_OF_HEAP.
 */
BOOL pifMenuText_Init(PifMenuText *p_owner, PifId id, uint8_t rows, uint8_t cols);

/**
 * @brief Gives back what pifMenuText_Init() took.
 */
void pifMenuText_Clear(PifMenuText *p_owner);

/**
 * @brief Blanks every row and clears every attribute.
 *
 * A screen that writes all of its rows every time does not need it. One that writes a list shorter than the
 * screen does: it is what wipes the rows under the end of a list.
 */
void pifMenuText_Blank(PifMenuText *p_owner);

/**
 * @brief Writes one row, padded with spaces to the full width and cut at it.
 *
 * @param row The row. One past the end does nothing.
 * @param p_text The text. NULL blanks the row.
 */
void pifMenuText_Line(PifMenuText *p_owner, uint8_t row, const char *p_text);

/**
 * @brief Writes one row from a format whose arguments have already been gathered.
 *
 * It is for the wrapper an application puts round it -- one that takes its format out of flash, say -- and
 * which holds a va_list that cannot be passed on as arguments.
 *
 * @param row The row. One past the end does nothing.
 * @param p_args Arguments of the format.
 * @param p_format Format string.
 */
void pifMenuText_PrintFormat(PifMenuText *p_owner, uint8_t row, va_list *p_args, const char *p_format);

/**
 * @brief Writes one row from a format, as pifMenuText_Line() does with the result.
 *
 * The conversions are those of pif_PrintFormat(). There is no buffer of its own: it is built in the row.
 *
 * @param row The row. One past the end does nothing.
 * @param p_format Format string, followed by its arguments.
 */
void pifMenuText_Printf(PifMenuText *p_owner, uint8_t row, const char *p_format, ...);

/**
 * @brief Says how a row is to be drawn, which the one drawing it reads back.
 *
 * pifMenuText does nothing with it beyond noticing that it changed: a display that cannot draw a row the
 * other way round may mark its cursor some other way, or ignore it.
 *
 * @param row The row. One past the end does nothing.
 * @param attr PIF_MENU_TEXT_A_INVERSE, or 0.
 */
void pifMenuText_SetAttr(PifMenuText *p_owner, uint8_t row, uint8_t attr);

/**
 * @brief One row as it should be shown: _cols characters and a NUL. "" for a row past the end.
 */
const char *pifMenuText_Row(PifMenuText *p_owner, uint8_t row);

/**
 * @brief How that row is to be drawn. 0 for a row past the end.
 */
uint8_t pifMenuText_Attr(PifMenuText *p_owner, uint8_t row);

/**
 * @brief Whether a row differs from what the display was last given, in its text or in how it is drawn.
 */
BOOL pifMenuText_IsChanged(PifMenuText *p_owner, uint8_t row);

/**
 * @brief Says that row has been sent, so that it is not sent again until it changes.
 *
 * Whoever drives the display calls it, once the row is away. A second reader of the same screen -- a
 * terminal echo, a second display -- reads the row in the same round, before it is accepted.
 */
void pifMenuText_Accept(PifMenuText *p_owner, uint8_t row);

/**
 * @brief Forgets what the display has, so that every row is sent again.
 *
 * It is for a display that was switched off and on, or that stopped answering and came back: what it holds
 * is not known any more.
 */
void pifMenuText_Repaint(PifMenuText *p_owner);

/**
 * @brief Rows of the screen.
 */
PIF_STATIC_INLINE uint8_t pifMenuText_Rows(PifMenuText *p_owner) { return p_owner->_rows; }

/**
 * @brief Characters a row.
 */
PIF_STATIC_INLINE uint8_t pifMenuText_Cols(PifMenuText *p_owner) { return p_owner->_cols; }

#ifdef __cplusplus
}
#endif


#endif	// PIF_MENU_TEXT_H
