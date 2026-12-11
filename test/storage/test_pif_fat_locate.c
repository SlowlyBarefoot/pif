// SPDX-License-Identifier: BSD-3-Clause
// pifFatLocate_File over a card that is synthesized rather than held in memory. The locator only ever reads
// the boot record, the FAT and the root directory, so nothing of the data area has to exist: every sector it
// asks for is built from the geometry as it is asked for. That is what lets a FAT32 volume be tested at all,
// since the smallest real one is over 33MB.
//
// Both kinds are run, because what tells them apart is the count of data clusters and nothing else: FAT16
// below 65525 of them, FAT32 above. A card is also tried the two ways it comes: with the partition table it
// is sold with, and without one, as a PC often leaves it.
#include "storage/pif_fat_locate.h"

#include <stdio.h>
#include <string.h>


#define CHECK(COND) \
    do { \
        if (!(COND)) { \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #COND); \
            s_failed = TRUE; \
            return; \
        } \
    } while (0)

#define SEC             PIF_SD_SECTOR_SIZE
#define FILE_CLUSTERS   3                   // what RING.BIN takes, so a chain is really walked

static BOOL s_failed;

// The volume the card answers with. One builder serves FAT16 and FAT32.
typedef struct StGeo
{
    uint8_t bits;                           // 16 or 32
    uint8_t sec_per_clus;
    uint8_t num_fats;
    uint16_t reserved;
    uint16_t root_entries;                  // FAT16 only; 0 says FAT32
    uint32_t clusters;                      // data clusters, which is what picks the kind
    uint32_t fat_size;                      // sectors of one FAT
    uint32_t part_lba;                      // 0 for a volume with no partition table
    uint32_t root_cluster;                  // FAT32 only
    uint32_t file_cluster;
    uint32_t file_size;
    uint8_t file_attr;
    BOOL fragment;                          // the file is scattered
    BOOL hide;                              // the root directory holds no such file
    BOOL unformatted;                       // no 0xAA55 at the end of the first sector
} Geo;

static Geo s_geo;
static PifSd s_sd;
static uint8_t s_sector[SEC];


static void _putLe16(uint8_t *p, uint16_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
}

static void _putLe32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

static uint32_t _rootSectors(void)
{
    return ((uint32_t)s_geo.root_entries * 32 + SEC - 1) / SEC;
}

// Where the data area begins, counted from the start of the volume.
static uint32_t _dataAtRel(void)
{
    return s_geo.reserved + (uint32_t)s_geo.num_fats * s_geo.fat_size + _rootSectors();
}

static uint32_t _totalSectors(void)
{
    return _dataAtRel() + s_geo.clusters * s_geo.sec_per_clus;
}

// Where the file begins, counted from the start of the card: what the locator has to work out.
static uint32_t _fileFirstSector(void)
{
    return s_geo.part_lba + _dataAtRel() + (s_geo.file_cluster - 2) * s_geo.sec_per_clus;
}

static void _mbr(uint8_t *p)
{
    uint8_t *p_entry = p + 446;

    p_entry[0] = 0x80;
    p_entry[4] = s_geo.bits == 32 ? 0x0C : 0x06;
    _putLe32(p_entry + 8, s_geo.part_lba);
    _putLe32(p_entry + 12, _totalSectors());
    _putLe16(p + 510, 0xAA55);
}

static void _bpb(uint8_t *p)
{
    uint32_t total = _totalSectors();

    p[0] = 0xEB;
    p[1] = 0x58;
    p[2] = 0x90;
    memcpy(p + 3, "MSDOS5.0", 8);
    _putLe16(p + 11, SEC);
    p[13] = s_geo.sec_per_clus;
    _putLe16(p + 14, s_geo.reserved);
    p[16] = s_geo.num_fats;
    _putLe16(p + 17, s_geo.root_entries);
    p[21] = 0xF8;
    if (s_geo.bits == 16) {
        _putLe16(p + 19, total < 0x10000UL ? (uint16_t)total : 0);
        if (total >= 0x10000UL) _putLe32(p + 32, total);
        _putLe16(p + 22, (uint16_t)s_geo.fat_size);
    }
    else {
        _putLe32(p + 32, total);
        _putLe32(p + 36, s_geo.fat_size);
        _putLe32(p + 44, s_geo.root_cluster);
    }
    if (!s_geo.unformatted) _putLe16(p + 510, 0xAA55);
}

// One sector of the FAT, built from the chain the test wants.
static void _fat(uint8_t *p, uint32_t index)
{
    uint32_t wide = s_geo.bits == 32 ? 4 : 2, per = SEC / wide, first = index * per, i;
    uint32_t eoc = s_geo.bits == 32 ? 0x0FFFFFFFUL : 0xFFFFUL;

    for (i = 0; i < per; i++) {
        uint32_t cluster = first + i, value = 0;

        if (cluster == 0) value = eoc - 7;
        else if (cluster == 1) value = eoc;
        else if (s_geo.bits == 32 && cluster == s_geo.root_cluster) value = eoc;
        else if (cluster >= s_geo.file_cluster && cluster < s_geo.file_cluster + FILE_CLUSTERS) {
            if (cluster + 1 == s_geo.file_cluster + FILE_CLUSTERS) value = eoc;
            else if (s_geo.fragment && cluster == s_geo.file_cluster) value = cluster + 9;
            else value = cluster + 1;
        }
        if (s_geo.bits == 32) _putLe32(p + i * 4, value);
        else _putLe16(p + i * 2, (uint16_t)value);
    }
}

// The first sector of the root directory: things to walk past, then the file.
static void _rootDir(uint8_t *p)
{
    uint8_t *p_entry = p;

    p_entry[0] = 0x41;                      // a piece of a long name, skipped by its attribute
    p_entry[11] = 0x0F;
    p_entry += 32;

    memcpy(p_entry, "PIFCARD    ", 11);     // the label of the volume
    p_entry[11] = 0x08;
    p_entry += 32;

    p_entry[0] = 0xE5;                      // deleted
    memcpy(p_entry + 1, "LD     TXT", 10);
    p_entry += 32;

    if (!s_geo.hide) {
        memcpy(p_entry, "RING    BIN", 11);
        p_entry[11] = s_geo.file_attr;
        _putLe16(p_entry + 20, (uint16_t)(s_geo.file_cluster >> 16));
        _putLe16(p_entry + 26, (uint16_t)s_geo.file_cluster);
        _putLe32(p_entry + 28, s_geo.file_size);
        p_entry += 32;
    }
    p_entry[0] = 0x00;                      // the directory ends here
}

static BOOL _cardStart(PifSd *p_owner)
{
    p_owner->_type = PIF_SDT_SDHC;
    p_owner->_sectors = s_geo.part_lba + _totalSectors();
    return TRUE;
}

static BOOL _cardRead(PifSd *p_owner, uint32_t sector, uint8_t *p_data, uint32_t count)
{
    uint32_t base = s_geo.part_lba, root_at = base + s_geo.reserved + s_geo.num_fats * s_geo.fat_size;

    (void)p_owner;
    for (; count; count--, sector++, p_data += SEC) {
        memset(p_data, 0, SEC);
        if (base && sector == 0) {
            _mbr(p_data);
        }
        else if (sector == base) {
            _bpb(p_data);
        }
        else if (sector >= base + s_geo.reserved && sector < root_at) {
            _fat(p_data, (sector - base - s_geo.reserved) % s_geo.fat_size);
        }
        else if (s_geo.bits == 16 && sector == root_at) {
            _rootDir(p_data);
        }
        else if (s_geo.bits == 32 && sector == base + _dataAtRel()) {
            _rootDir(p_data);               // the first sector of the root cluster
        }
    }
    return TRUE;
}

static BOOL _cardWrite(PifSd *p_owner, uint32_t sector, const uint8_t *p_data, uint32_t count)
{
    (void)p_owner;
    (void)sector;
    (void)p_data;
    (void)count;
    s_failed = TRUE;                        // the locator must never write
    return FALSE;
}

// No operations that leave the CPU alone: pif_fat_locate reads with pifSd_Read().
static const PifSdOps kCardOps = { _cardStart, _cardRead, _cardWrite, NULL, NULL };

// A FAT32 card of about 258MB: 65600 clusters of 4KB, which is just over the 65525 that make it a FAT32.
static void _fat32(void)
{
    memset(&s_geo, 0, sizeof(s_geo));
    s_geo.bits = 32;
    s_geo.sec_per_clus = 8;
    s_geo.num_fats = 2;
    s_geo.reserved = 32;
    s_geo.root_entries = 0;
    s_geo.clusters = 65600;
    s_geo.fat_size = ((s_geo.clusters + 2) * 4 + SEC - 1) / SEC;
    s_geo.part_lba = 2048;
    s_geo.root_cluster = 2;
    s_geo.file_cluster = 3;
    s_geo.file_size = FILE_CLUSTERS * s_geo.sec_per_clus * SEC;
    s_geo.file_attr = 0x20;
}

// A FAT16 card of about 16MB: 8000 clusters of 2KB, well under the 65525.
static void _fat16(void)
{
    memset(&s_geo, 0, sizeof(s_geo));
    s_geo.bits = 16;
    s_geo.sec_per_clus = 4;
    s_geo.num_fats = 2;
    s_geo.reserved = 1;
    s_geo.root_entries = 512;
    s_geo.clusters = 8000;
    s_geo.fat_size = ((s_geo.clusters + 2) * 2 + SEC - 1) / SEC;
    s_geo.part_lba = 2048;
    s_geo.root_cluster = 0;
    s_geo.file_cluster = 2;                 // the first data cluster: a FAT16 root is not one
    s_geo.file_size = FILE_CLUSTERS * s_geo.sec_per_clus * SEC;
    s_geo.file_attr = 0x20;
}

static void _testFat32(void)
{
    PifFatFile file;

    _fat32();
    CHECK(pifSd_Start(&s_sd));
    CHECK(pifFatLocate_File(&s_sd, s_sector, "RING.BIN", &file));
    CHECK(file._fat_bits == 32);
    CHECK(file._first_sector == _fileFirstSector());
    CHECK(file._sectors == FILE_CLUSTERS * s_geo.sec_per_clus);
    CHECK(file._size == s_geo.file_size);
    CHECK(file._cluster_size == (uint32_t)s_geo.sec_per_clus * SEC);

    // Without a partition table the volume sits at sector 0, which moves the file with it.
    s_geo.part_lba = 0;
    CHECK(pifSd_Start(&s_sd));
    CHECK(pifFatLocate_File(&s_sd, s_sector, "RING.BIN", &file));
    CHECK(file._first_sector == _fileFirstSector());
}

static void _testFat16(void)
{
    PifFatFile file;

    _fat16();
    CHECK(pifSd_Start(&s_sd));
    CHECK(pifFatLocate_File(&s_sd, s_sector, "RING.BIN", &file));
    CHECK(file._fat_bits == 16);
    CHECK(file._first_sector == _fileFirstSector());
    CHECK(file._sectors == FILE_CLUSTERS * s_geo.sec_per_clus);
    CHECK(file._cluster_size == (uint32_t)s_geo.sec_per_clus * SEC);

    s_geo.part_lba = 0;
    CHECK(pifSd_Start(&s_sd));
    CHECK(pifFatLocate_File(&s_sd, s_sector, "RING.BIN", &file));
    CHECK(file._first_sector == _fileFirstSector());
}

static void _testName(void)
{
    PifFatFile file;

    _fat32();
    CHECK(pifSd_Start(&s_sd));
    CHECK(pifFatLocate_File(&s_sd, s_sector, "ring.bin", &file));       // case does not matter
    CHECK(pifFatLocate_File(&s_sd, s_sector, "RiNg.BiN", &file));

    // Anything that is no 8.3 name is refused before the card is touched at all.
    pif_error = E_SUCCESS;
    CHECK(!pifFatLocate_File(&s_sd, s_sector, "TOOLONGNAME.BIN", &file) && pif_error == E_INVALID_PARAM);
    CHECK(!pifFatLocate_File(&s_sd, s_sector, "RING.BINARY", &file) && pif_error == E_INVALID_PARAM);
    CHECK(!pifFatLocate_File(&s_sd, s_sector, "", &file) && pif_error == E_INVALID_PARAM);
    CHECK(!pifFatLocate_File(&s_sd, s_sector, ".BIN", &file) && pif_error == E_INVALID_PARAM);
    CHECK(!pifFatLocate_File(NULL, s_sector, "RING.BIN", &file) && pif_error == E_INVALID_PARAM);
}

static void _testRefuses(void)
{
    PifFatFile file;

    _fat32();
    CHECK(pifSd_Start(&s_sd));

    s_geo.hide = TRUE;
    pif_error = E_SUCCESS;
    CHECK(!pifFatLocate_File(&s_sd, s_sector, "RING.BIN", &file) && pif_error == E_CANNOT_FOUND);
    s_geo.hide = FALSE;

    // A chain with a hole in it: the sectors after the hole belong to something else.
    s_geo.fragment = TRUE;
    pif_error = E_SUCCESS;
    CHECK(!pifFatLocate_File(&s_sd, s_sector, "RING.BIN", &file) && pif_error == E_WRONG_DATA);
    s_geo.fragment = FALSE;

    // A directory, and a file with no cluster of its own, hold no sectors to use.
    s_geo.file_attr = 0x10;
    pif_error = E_SUCCESS;
    CHECK(!pifFatLocate_File(&s_sd, s_sector, "RING.BIN", &file) && pif_error == E_WRONG_DATA);
    s_geo.file_attr = 0x20;

    s_geo.file_cluster = 0;
    pif_error = E_SUCCESS;
    CHECK(!pifFatLocate_File(&s_sd, s_sector, "RING.BIN", &file) && pif_error == E_WRONG_DATA);
    s_geo.file_cluster = 3;

    // A file shorter than a sector gives nothing to work with.
    s_geo.file_size = 100;
    pif_error = E_SUCCESS;
    CHECK(!pifFatLocate_File(&s_sd, s_sector, "RING.BIN", &file) && pif_error == E_WRONG_DATA);
}

static void _testNotFormatted(void)
{
    PifFatFile file;

    _fat32();
    s_geo.unformatted = TRUE;
    s_geo.part_lba = 0;                     // nothing says 0xAA55, so there is no volume to find
    CHECK(pifSd_Start(&s_sd));
    pif_error = E_SUCCESS;
    CHECK(!pifFatLocate_File(&s_sd, s_sector, "RING.BIN", &file) && pif_error == E_IS_NOT_FORMATED);

    // A card of too few clusters is a FAT12, which this does not read.
    _fat32();
    s_geo.bits = 16;                        // built as a FAT16, but with a FAT12's worth of clusters
    s_geo.root_entries = 512;
    s_geo.clusters = 1000;
    s_geo.fat_size = 8;
    s_geo.file_cluster = 2;
    CHECK(pifSd_Start(&s_sd));
    pif_error = E_SUCCESS;
    CHECK(!pifFatLocate_File(&s_sd, s_sector, "RING.BIN", &file) && pif_error == E_CANNOT_USE);
}

static const struct {
    const char *p_name;
    void (*run)(void);
} s_tests[] = {
    { "FAT32", _testFat32 },
    { "FAT16", _testFat16 },
    { "name", _testName },
    { "refuses", _testRefuses },
    { "not a FAT16 or FAT32 volume", _testNotFormatted },
};

int main(void)
{
    int failed = 0;
    size_t i;

    if (!pifSd_Init(&s_sd, PIF_ID_AUTO, PIF_SDB_SPI, &kCardOps)) {
        printf("FAIL sd init\n");
        return 1;
    }

    printf("pif_fat_locate\n");
    for (i = 0; i < sizeof(s_tests) / sizeof(s_tests[0]); i++) {
        s_failed = FALSE;
        (*s_tests[i].run)();
        printf("  %s %s\n", s_failed ? "FAIL" : "ok  ", s_tests[i].p_name);
        if (s_failed) failed++;
    }
    printf("%d failed\n", failed);
    return failed ? 1 : 0;
}
