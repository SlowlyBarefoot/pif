// SPDX-License-Identifier: BSD-3-Clause
// The flash of an MCU in memory, with what such a flash asks of its client: pages of one size erased whole, a
// program unit every program is aligned to and a multiple of, and a unit that refuses a second program before
// its page has been erased again, as flash with ECC on it does. Anything the client gets wrong is kept in
// s_int_broken, which the test looks at.
//
// Also a medium written in place, an FRAM or an SD card, which has no erase at all.
#ifndef INT_FLASH_EMU_H
#define INT_FLASH_EMU_H

#include "storage/pif_littlefs.h"


#define INT_EMU_BASE		0x08020000UL		// Where the flash is mapped, as the client addresses it
#define INT_EMU_PAGE		2048				// Erase unit
#define INT_EMU_PROGRAM		8					// Program unit, a double word
#define INT_EMU_PAGES		16
#define INT_EMU_SIZE		(INT_EMU_PAGE * INT_EMU_PAGES)

#define FRAM_EMU_SIZE		0x4000UL			// A medium written in place, addressed from 0

static uint8_t s_int_media[INT_EMU_SIZE];
static uint8_t s_int_written[INT_EMU_SIZE / INT_EMU_PROGRAM];	// Units programmed since their page was erased
static int s_int_program_count, s_int_erase_count;
static BOOL s_int_broken;				// A program or an erase the flash would not have taken
static int s_int_cut_after = -1;		// Programs that go through before the power is cut, -1 for never
static BOOL s_int_power_cut;			// The power was cut: nothing more reaches the media

static uint8_t s_fram_media[FRAM_EMU_SIZE];


static void _intReset(void)
{
    memset(s_int_media, 0xFF, sizeof(s_int_media));
    memset(s_int_written, 0, sizeof(s_int_written));
    s_int_program_count = s_int_erase_count = 0;
    s_int_broken = FALSE;
    s_int_cut_after = -1;
    s_int_power_cut = FALSE;
}

static BOOL _intRead(PifContext *p_context, uint32_t addr, uint8_t *p_data, size_t size)
{
    (void)p_context;

    if (addr < INT_EMU_BASE || addr + size > INT_EMU_BASE + INT_EMU_SIZE) {
        s_int_broken = TRUE;
        return FALSE;
    }
    // Memory mapped, so a read is a copy and takes any address and any length.
    memcpy(p_data, s_int_media + (addr - INT_EMU_BASE), size);
    return TRUE;
}

static BOOL _intProgram(PifContext *p_context, uint32_t addr, const uint8_t *p_data, size_t size)
{
    uint32_t offset, i;

    (void)p_context;

    if (addr < INT_EMU_BASE || addr + size > INT_EMU_BASE + INT_EMU_SIZE ||
            (addr - INT_EMU_BASE) % INT_EMU_PROGRAM || size % INT_EMU_PROGRAM || !size) {
        s_int_broken = TRUE;
        return FALSE;
    }
    offset = addr - INT_EMU_BASE;
    s_int_program_count++;
    if (s_int_cut_after >= 0 && s_int_program_count > s_int_cut_after) s_int_power_cut = TRUE;
    // With the power gone the device does nothing at all, and says nothing either.
    if (s_int_power_cut) return TRUE;

    for (i = 0; i < size; i += INT_EMU_PROGRAM) {
        // A unit that has been programmed since its page was erased is refused, as ECC flash refuses it.
        if (s_int_written[(offset + i) / INT_EMU_PROGRAM]) {
            s_int_broken = TRUE;
            return FALSE;
        }
    }

    for (i = 0; i < size; i += INT_EMU_PROGRAM) {
        s_int_written[(offset + i) / INT_EMU_PROGRAM] = 1;
    }
    memcpy(s_int_media + offset, p_data, size);
    return TRUE;
}

static BOOL _intErase(PifContext *p_context, uint32_t addr)
{
    uint32_t offset;

    (void)p_context;

    if (addr < INT_EMU_BASE || addr + INT_EMU_PAGE > INT_EMU_BASE + INT_EMU_SIZE ||
            (addr - INT_EMU_BASE) % INT_EMU_PAGE) {
        s_int_broken = TRUE;
        return FALSE;
    }
    s_int_erase_count++;
    if (s_int_power_cut) return TRUE;

    offset = addr - INT_EMU_BASE;
    memset(s_int_media + offset, 0xFF, INT_EMU_PAGE);
    memset(s_int_written + offset / INT_EMU_PROGRAM, 0, INT_EMU_PAGE / INT_EMU_PROGRAM);
    return TRUE;
}

static const PifLittlefsOps s_int_ops = { _intRead, _intProgram, _intErase };


static BOOL _framRead(PifContext *p_context, uint32_t addr, uint8_t *p_data, size_t size)
{
    (void)p_context;

    if (addr + size > FRAM_EMU_SIZE) return FALSE;
    memcpy(p_data, s_fram_media + addr, size);
    return TRUE;
}

static BOOL _framWrite(PifContext *p_context, uint32_t addr, const uint8_t *p_data, size_t size)
{
    (void)p_context;

    if (addr + size > FRAM_EMU_SIZE) return FALSE;
    // Written in place: a byte takes whatever is written over it, with no erase and no rule about bits.
    memcpy(s_fram_media + addr, p_data, size);
    return TRUE;
}

/// No erase at all, which is what the third function being NULL means.
static const PifLittlefsOps s_fram_ops = { _framRead, _framWrite, NULL };

#endif  // INT_FLASH_EMU_H
