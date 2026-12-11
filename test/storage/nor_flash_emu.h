// SPDX-License-Identifier: BSD-3-Clause
// An SPI NOR flash in memory on a PifSpiPort, with the JEDEC commands pif_nor_flash sends: programming that only
// clears bits and wraps within its page, a write enable latch that every program and erase needs and clears, and a
// busy bit that stays up for a few reads of the status register.
//
// It listens on the wire, not above it: a chip select opens a frame, the first byte is the command, the next ones
// are its address, and what follows is the data. So what the test sees is the bytes pif_spi puts on the bus.
#ifndef NOR_FLASH_EMU_H
#define NOR_FLASH_EMU_H

#include "communication/pif_spi.h"

#include <stdio.h>


#define EMU_CAPACITY		0x10000UL		// 64KB, as the JEDEC ID below says
#define EMU_PAGE			256
#define EMU_SECTOR			4096

static PifSpiPort s_emu_port;
static uint8_t s_emu_media[EMU_CAPACITY];
static uint8_t s_emu_jedec[3] = { 0xEF, 0x40, 0x10 };
static BOOL s_emu_wel;
static int s_emu_busy;					// Status reads left that show the device busy
static int s_emu_busy_reads = 2;		// What a program or erase leaves it at
static int s_emu_program_count, s_emu_erase_count;
static int s_emu_cut_after = -1;		// Programs that go through before the power is cut, -1 for never
static BOOL s_emu_power_cut;			// The power was cut: nothing more is programmed or erased
static BOOL s_emu_crossed_page;			// A program went past the end of its page
static BOOL s_emu_ignored;				// A program or erase came without the write enable, or while busy
static uint8_t s_emu_ear;				// Extended address register: the bank the three address bytes count in
static int s_emu_ear_writes;			// Times it was written
static uint32_t s_emu_last_addr;		// Where the read, program or erase that came last went, bank and all

// The frame on the wire: what the chip select opened, how far into it the bytes are.
static BOOL s_emu_open;					// A chip select is low
static uint8_t s_emu_cmd;				// Its first byte
static int s_emu_head;					// Header bytes of the frame seen so far, command included
static int s_emu_head_len;				// Header bytes this command takes
static uint32_t s_emu_arg;				// The header bytes after the command, as one number
static size_t s_emu_data;				// Data bytes of the frame seen so far
static uint32_t s_emu_page;				// Page a program stays inside
static BOOL s_emu_programming;			// The program of this frame goes through
static BOOL s_emu_read_ignored;			// The read of this frame came while busy

// The media is one bank wide and lies in every bank, so an address says which bank was named without the
// emulator having to hold a device of 32MB.
#define EMU_FULL_ADDR(ADDR24)	(((uint32_t)s_emu_ear << 24) | (ADDR24))


static void _emuReset(void)
{
    memset(s_emu_media, 0xFF, sizeof(s_emu_media));
    s_emu_wel = FALSE;
    s_emu_busy = 0;
    s_emu_program_count = s_emu_erase_count = 0;
    s_emu_cut_after = -1;
    s_emu_power_cut = FALSE;
    s_emu_crossed_page = FALSE;
    s_emu_ignored = FALSE;
    s_emu_ear = 0;
    s_emu_ear_writes = 0;
    s_emu_last_addr = 0;
    s_emu_open = FALSE;
    s_emu_head = s_emu_head_len = 0;
}

static BOOL _emuMayChange(void)
{
    if (s_emu_busy || !s_emu_wel) {
        s_emu_ignored = TRUE;
        return FALSE;
    }
    s_emu_wel = FALSE;
    return !s_emu_power_cut;
}

// Header bytes a command takes, its own byte included: the ones that carry a 24-bit address take four.
static int _emuHeadLen(uint8_t cmd)
{
    switch (cmd) {
    case 0x20:	// Sector erase
    case 0x03:	// Read data
    case 0x02:	// Page program
        return 4;
    case 0xC5:	// Write extended address register
        return 2;
    default:
        return 1;
    }
}

// The header is complete: what the frame does to the chip, for the commands whose data phase needs it set up.
static void _emuHeadDone(void)
{
    uint32_t addr = s_emu_arg & 0xFFFFFF;

    switch (s_emu_cmd) {
    case 0x03:
        // Ignored while busy: the bus reads as ones.
        s_emu_read_ignored = s_emu_busy != 0;
        if (s_emu_read_ignored) s_emu_ignored = TRUE;
        else s_emu_last_addr = EMU_FULL_ADDR(addr);
        break;

    case 0x02:
        if (!_emuMayChange()) break;
        if (s_emu_cut_after >= 0 && s_emu_program_count >= s_emu_cut_after) {
            s_emu_power_cut = TRUE;
            break;
        }
        s_emu_last_addr = EMU_FULL_ADDR(addr);
        s_emu_page = addr / EMU_PAGE * EMU_PAGE;
        s_emu_programming = TRUE;
        break;
    }
}

// One data byte of the frame: what the chip answers with, and what it takes in.
static uint8_t _emuData(uint8_t out)
{
    uint32_t addr = s_emu_arg & 0xFFFFFF;
    uint8_t in = 0xFF;

    switch (s_emu_cmd) {
    case 0x9F:
        in = s_emu_data < 3 ? s_emu_jedec[s_emu_data] : 0;
        break;

    case 0x05:
        in = (s_emu_busy ? 0x01 : 0) | (s_emu_wel ? 0x02 : 0);
        break;

    case 0x03:
        in = s_emu_read_ignored ? 0xFF : s_emu_media[(addr + s_emu_data) % EMU_CAPACITY];
        break;

    case 0x02:
        if (s_emu_programming) {
            s_emu_media[(s_emu_page + (addr + s_emu_data) % EMU_PAGE) % EMU_CAPACITY] &= out;
        }
        break;
    }
    s_emu_data++;
    return in;
}

// The chip select went high: what the frame does to the chip, for the commands that are over by then.
static void _emuEndFrame(void)
{
    uint32_t addr = s_emu_arg & 0xFFFFFF;

    if (s_emu_head < s_emu_head_len) return;		// Cut short: the chip would make nothing of it

    switch (s_emu_cmd) {
    case 0x06:
        if (!s_emu_data && !s_emu_busy) s_emu_wel = TRUE;
        break;

    case 0x20:
        if (s_emu_data || !_emuMayChange()) break;
        s_emu_last_addr = EMU_FULL_ADDR(addr);
        addr %= EMU_CAPACITY;
        memset(s_emu_media + addr / EMU_SECTOR * EMU_SECTOR, 0xFF, EMU_SECTOR);
        s_emu_erase_count++;
        s_emu_busy = s_emu_busy_reads;
        break;

    // Write Extended Address Register, which takes the write enable like a program does.
    case 0xC5:
        if (s_emu_data || !_emuMayChange()) break;
        s_emu_ear = (uint8_t)s_emu_arg;
        s_emu_ear_writes++;
        break;

    case 0xC7:
        if (s_emu_data || !_emuMayChange()) break;
        memset(s_emu_media, 0xFF, sizeof(s_emu_media));
        s_emu_erase_count++;
        s_emu_busy = s_emu_busy_reads;
        break;

    case 0x05:
        if (s_emu_data && s_emu_busy) s_emu_busy--;
        break;

    case 0x02:
        if (!s_emu_programming) break;
        if (addr % EMU_PAGE + s_emu_data > EMU_PAGE) s_emu_crossed_page = TRUE;
        s_emu_program_count++;
        s_emu_busy = s_emu_busy_reads;
        break;
    }
}

static void _emuSelect(PifSpiDevice *p_owner, BOOL select)
{
    (void)p_owner;

    if (select) {
        s_emu_open = TRUE;
        s_emu_cmd = 0;
        s_emu_head = 0;
        s_emu_head_len = 1;
        s_emu_arg = 0;
        s_emu_data = 0;
        s_emu_page = 0;
        s_emu_programming = FALSE;
        s_emu_read_ignored = FALSE;
    }
    else if (s_emu_open) {
        s_emu_open = FALSE;
        _emuEndFrame();
    }
}

static BOOL _emuTransfer(PifSpiPort *p_owner, const uint8_t *p_write, uint8_t *p_read, size_t size)
{
    uint8_t out, in;
    size_t i;

    (void)p_owner;

    // Bytes clocked with nothing selected reach no chip.
    if (!s_emu_open) return TRUE;

    for (i = 0; i < size; i++) {
        out = p_write ? p_write[i] : 0xFF;
        if (s_emu_head < s_emu_head_len) {
            if (!s_emu_head) {
                s_emu_cmd = out;
                s_emu_head_len = _emuHeadLen(out);
            }
            else {
                s_emu_arg = (s_emu_arg << 8) | out;
            }
            s_emu_head++;
            in = 0xFF;
            if (s_emu_head == s_emu_head_len) _emuHeadDone();
        }
        else {
            in = _emuData(out);
        }
        if (p_read) p_read[i] = in;
    }
    return TRUE;
}

static BOOL _emuInit(void)
{
    pifSpiPort_Clear(&s_emu_port);
    if (!pifSpiPort_Init(&s_emu_port, PIF_ID_AUTO, 2)) return FALSE;
    s_emu_port.act_select = _emuSelect;
    s_emu_port.act_transfer = _emuTransfer;
    _emuReset();
    return TRUE;
}

static void _emuClear(void)
{
    pifSpiPort_Clear(&s_emu_port);
}

#endif  // NOR_FLASH_EMU_H
