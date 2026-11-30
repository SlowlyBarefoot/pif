// SPDX-License-Identifier: BSD-3-Clause
#include "storage/pif_fat_locate.h"

#include <string.h>

// Offsets in the BIOS parameter block of a FAT volume, at the start of its first sector.
#define BPB_BYTES_PER_SEC	11		// u16
#define BPB_SEC_PER_CLUS	13		// u8
#define BPB_RESERVED		14		// u16
#define BPB_NUM_FATS		16		// u8
#define BPB_ROOT_ENTRIES	17		// u16, FAT16
#define BPB_TOTAL_SEC_16	19		// u16, 0 when the count does not fit
#define BPB_FAT_SIZE_16		22		// u16, 0 on FAT32
#define BPB_TOTAL_SEC_32	32		// u32
#define BPB_FAT_SIZE_32		36		// u32, FAT32
#define BPB_ROOT_CLUSTER	44		// u32, FAT32
#define BPB_SIGNATURE		510		// u16, 0xAA55

// The partition table of a master boot record, four entries of 16 bytes.
#define MBR_TABLE			446
#define MBR_ENTRY			16
#define MBR_AT_TYPE			4		// u8, 0 for an entry that is not used
#define MBR_AT_LBA			8		// u32, where the partition begins

// A directory entry, 32 bytes.
#define DIR_SIZE			32
#define DIR_AT_NAME			0		// 11 bytes, 8.3, space padded, upper case
#define DIR_AT_ATTR			11		// u8
#define DIR_AT_CLUS_HI		20		// u16, FAT32
#define DIR_AT_CLUS_LO		26		// u16
#define DIR_AT_SIZE			28		// u32

#define DIR_FREE			0xE5	// first byte of an entry that was deleted
#define DIR_END				0x00	// first byte of the entry after the last one in use

#define ATTR_VOLUME			0x08
#define ATTR_DIRECTORY		0x10
#define ATTR_LFN			0x0F	// a piece of a long name, which sits before the 8.3 entry it belongs to

#define SECTOR_SIZE			PIF_SD_SECTOR_SIZE


// What the BIOS parameter block says, in the terms the search needs.
typedef struct StVolume
{
	uint32_t fat_at;				///< First sector of the first FAT
	uint32_t fat_size;				///< Sectors of one FAT
	uint32_t data_at;				///< First sector of the data area, where cluster 2 begins
	uint32_t root_at;				///< FAT16: first sector of the root directory
	uint32_t root_cluster;			///< FAT32: first cluster of the root directory
	uint32_t clusters;				///< Data clusters of the volume
	uint32_t root_sectors;			///< FAT16: sectors of the root directory
	uint8_t sec_per_clus;
	uint8_t bits;					///< 16 or 32
} Volume;


static uint16_t _le16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t _le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static BOOL _read(PifSd *p_sd, uint32_t sector, uint8_t *p_data)
{
	if (pifSd_Read(p_sd, sector, p_data, 1)) return TRUE;
	pif_error = E_ACCESS_FAILED;
	return FALSE;
}

// TRUE when the sector begins with a parameter block rather than a partition table. A card is sold with a
// partition table and is often formatted again without one, so both have to be taken.
static BOOL _isBpb(const uint8_t *p)
{
	uint8_t sec_per_clus = p[BPB_SEC_PER_CLUS], num_fats = p[BPB_NUM_FATS];

	return _le16(p + BPB_BYTES_PER_SEC) == SECTOR_SIZE && num_fats >= 1 && num_fats <= 2 &&
			sec_per_clus && !(sec_per_clus & (sec_per_clus - 1)) && _le16(p + BPB_RESERVED);
}

// Reads the parameter block of the volume, through the partition table where there is one.
static BOOL _mount(PifSd *p_sd, uint8_t *p_sector, Volume *p_vol)
{
	uint32_t base = 0, fat_size, total, i;
	uint16_t reserved, root_entries;
	uint8_t num_fats;

	if (!_read(p_sd, 0, p_sector)) return FALSE;
	if (_le16(p_sector + BPB_SIGNATURE) != 0xAA55) {
		pif_error = E_IS_NOT_FORMATED;
		return FALSE;
	}
	if (!_isBpb(p_sector)) {
		for (i = 0; i < 4; i++) {
			const uint8_t *p_entry = p_sector + MBR_TABLE + i * MBR_ENTRY;

			if (!p_entry[MBR_AT_TYPE]) continue;
			base = _le32(p_entry + MBR_AT_LBA);
			if (base) break;
		}
		if (!base) {
			pif_error = E_IS_NOT_FORMATED;
			return FALSE;
		}
		if (!_read(p_sd, base, p_sector)) return FALSE;
		if (_le16(p_sector + BPB_SIGNATURE) != 0xAA55 || !_isBpb(p_sector)) {
			pif_error = E_IS_NOT_FORMATED;
			return FALSE;
		}
	}
	if (_le16(p_sector + BPB_BYTES_PER_SEC) != SECTOR_SIZE) {
		pif_error = E_CANNOT_USE;
		return FALSE;
	}

	p_vol->sec_per_clus = p_sector[BPB_SEC_PER_CLUS];
	reserved = _le16(p_sector + BPB_RESERVED);
	num_fats = p_sector[BPB_NUM_FATS];
	root_entries = _le16(p_sector + BPB_ROOT_ENTRIES);
	fat_size = _le16(p_sector + BPB_FAT_SIZE_16);
	if (!fat_size) fat_size = _le32(p_sector + BPB_FAT_SIZE_32);
	total = _le16(p_sector + BPB_TOTAL_SEC_16);
	if (!total) total = _le32(p_sector + BPB_TOTAL_SEC_32);
	p_vol->root_sectors = ((uint32_t)root_entries * DIR_SIZE + SECTOR_SIZE - 1) / SECTOR_SIZE;
	p_vol->fat_at = base + reserved;
	p_vol->fat_size = fat_size;
	p_vol->root_at = p_vol->fat_at + (uint32_t)num_fats * fat_size;
	p_vol->data_at = p_vol->root_at + p_vol->root_sectors;
	p_vol->root_cluster = _le32(p_sector + BPB_ROOT_CLUSTER);

	if (!fat_size || !p_vol->sec_per_clus || total <= p_vol->data_at - base) {
		pif_error = E_IS_NOT_FORMATED;
		return FALSE;
	}
	p_vol->clusters = (total - (p_vol->data_at - base)) / p_vol->sec_per_clus;

	// The count of data clusters is what says which FAT it is; nothing else does.
	if (p_vol->clusters < 4085) {
		pif_error = E_CANNOT_USE;			// FAT12
		return FALSE;
	}
	p_vol->bits = p_vol->clusters < 65525 ? 16 : 32;
	if (p_vol->bits == 32 && (p_vol->root_cluster < 2 || p_vol->root_cluster >= p_vol->clusters + 2)) {
		pif_error = E_IS_NOT_FORMATED;
		return FALSE;
	}
	return TRUE;
}

// The entry a cluster points at. p_sector is used for the FAT sector, so what it held is gone.
static BOOL _fatNext(PifSd *p_sd, uint8_t *p_sector, const Volume *p_vol, uint32_t cluster, uint32_t *p_next)
{
	uint32_t at = p_vol->bits == 32 ? cluster * 4 : cluster * 2;

	if (at / SECTOR_SIZE >= p_vol->fat_size) {
		pif_error = E_WRONG_DATA;
		return FALSE;
	}
	if (!_read(p_sd, p_vol->fat_at + at / SECTOR_SIZE, p_sector)) return FALSE;
	at %= SECTOR_SIZE;
	*p_next = p_vol->bits == 32 ? (_le32(p_sector + at) & 0x0FFFFFFFUL) : _le16(p_sector + at);
	return TRUE;
}

// TRUE when the chain is a run of clusters one after the other, and how many there are.
static BOOL _isOnePiece(PifSd *p_sd, uint8_t *p_sector, const Volume *p_vol, uint32_t first, uint32_t *p_count)
{
	uint32_t cluster = first, next, count = 0, last = p_vol->bits == 32 ? 0x0FFFFFF7UL : 0xFFF7UL;

	for (;;) {
		if (++count > p_vol->clusters) {
			pif_error = E_WRONG_DATA;		// a chain that bites its own tail
			return FALSE;
		}
		if (!_fatNext(p_sd, p_sector, p_vol, cluster, &next)) return FALSE;
		if (next >= last) break;			// the end of the chain, or a cluster marked bad
		if (next != cluster + 1 || next >= p_vol->clusters + 2) {
			pif_error = E_WRONG_DATA;		// scattered: the sectors after it belong to something else
			return FALSE;
		}
		cluster = next;
	}
	*p_count = count;
	return TRUE;
}

static uint8_t _upper(char c)
{
	return (uint8_t)(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
}

// "ring.bin" as the 11 bytes a directory entry holds: "RING    BIN". FALSE when it is no 8.3 name.
static BOOL _shortName(const char *p_name, uint8_t *p_out)
{
	uint8_t i = 0, j;

	memset(p_out, ' ', 11);
	for (j = 0; p_name[i] && p_name[i] != '.'; i++, j++) {
		if (j >= 8) return FALSE;
		p_out[j] = _upper(p_name[i]);
	}
	if (!j) return FALSE;
	if (p_name[i] == '.') {
		i++;
		for (j = 8; p_name[i]; i++, j++) {
			if (j >= 11) return FALSE;
			p_out[j] = _upper(p_name[i]);
		}
	}
	return TRUE;
}

// Looks through the entries of one directory sector. Returns the entry found, DIR_END when the directory
// ends here, or NULL to go on.
static const uint8_t *_findInSector(const uint8_t *p_sector, const uint8_t *p_name, BOOL *p_end)
{
	const uint8_t *p_entry;
	uint16_t i;

	for (i = 0; i < SECTOR_SIZE; i += DIR_SIZE) {
		p_entry = p_sector + i;
		if (p_entry[DIR_AT_NAME] == DIR_END) {
			*p_end = TRUE;
			return NULL;
		}
		if (p_entry[DIR_AT_NAME] == DIR_FREE) continue;
		if ((p_entry[DIR_AT_ATTR] & ATTR_LFN) == ATTR_LFN) continue;		// a piece of a long name
		if (p_entry[DIR_AT_ATTR] & ATTR_VOLUME) continue;					// the label of the volume
		if (!memcmp(p_entry + DIR_AT_NAME, p_name, 11)) return p_entry;
	}
	return NULL;
}

BOOL pifFatLocate_File(PifSd *p_sd, uint8_t *p_sector, const char *p_name, PifFatFile *p_file)
{
	Volume vol;
	uint8_t name[11], entry[DIR_SIZE];
	const uint8_t *p_entry;
	uint32_t cluster, sector, left, count;
	BOOL end = FALSE, found = FALSE;

	if (!p_sd || !p_sector || !p_name || !p_file || !_shortName(p_name, name)) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!_mount(p_sd, p_sector, &vol)) return FALSE;

	// The root directory: a fixed run of sectors on FAT16, a chain of clusters on FAT32.
	cluster = vol.root_cluster;
	sector = vol.bits == 16 ? vol.root_at : vol.data_at;
	left = vol.bits == 16 ? vol.root_sectors : vol.sec_per_clus;
	if (vol.bits == 32) sector += (cluster - 2) * vol.sec_per_clus;
	while (!end && !found) {
		if (!_read(p_sd, sector, p_sector)) return FALSE;
		p_entry = _findInSector(p_sector, name, &end);
		if (p_entry) {
			memcpy(entry, p_entry, DIR_SIZE);		// p_sector is wanted for the FAT next
			found = TRUE;
			break;
		}
		if (end) break;
		sector++;
		if (--left) continue;
		if (vol.bits == 16) break;					// the root of a FAT16 is as long as it is

		// The cluster is done, so the FAT may take the scratch now.
		if (!_fatNext(p_sd, p_sector, &vol, cluster, &count)) return FALSE;
		if (count < 2 || count >= vol.clusters + 2) break;	// the root directory ends here
		cluster = count;
		sector = vol.data_at + (cluster - 2) * vol.sec_per_clus;
		left = vol.sec_per_clus;
	}
	if (!found) {
		pif_error = E_CANNOT_FOUND;
		return FALSE;
	}

	if (entry[DIR_AT_ATTR] & ATTR_DIRECTORY) {
		pif_error = E_WRONG_DATA;
		return FALSE;
	}
	cluster = ((uint32_t)_le16(entry + DIR_AT_CLUS_HI) << 16) | _le16(entry + DIR_AT_CLUS_LO);
	if (vol.bits == 16) cluster &= 0xFFFFUL;
	if (cluster < 2 || cluster >= vol.clusters + 2) {
		pif_error = E_WRONG_DATA;					// an empty file holds no sectors to write
		return FALSE;
	}
	if (!_isOnePiece(p_sd, p_sector, &vol, cluster, &count)) return FALSE;

	p_file->_size = _le32(entry + DIR_AT_SIZE);
	p_file->_cluster_size = (uint32_t)vol.sec_per_clus * SECTOR_SIZE;
	p_file->_first_sector = vol.data_at + (cluster - 2) * vol.sec_per_clus;
	p_file->_sectors = p_file->_size / SECTOR_SIZE;
	if (p_file->_sectors > count * vol.sec_per_clus) p_file->_sectors = count * vol.sec_per_clus;
	p_file->_fat_bits = vol.bits;
	if (!p_file->_sectors) {
		pif_error = E_WRONG_DATA;
		return FALSE;
	}
	return TRUE;
}
