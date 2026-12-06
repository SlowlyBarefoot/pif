// SPDX-License-Identifier: BSD-3-Clause
#include "storage/pif_littlefs.h"

#ifdef PIF_USE_LITTLEFS


/**
 * @fn _address
 * @brief Where a byte of a block is in the medium.
 * @param c Configuration of the file system.
 * @param block Block number.
 * @param off Offset in the block.
 * @return Address in the medium.
 */
static uint32_t _address(const struct lfs_config *c, lfs_block_t block, lfs_off_t off)
{
	PifLittlefs *p_owner = (PifLittlefs *)c->context;

	return p_owner->_base + block * c->block_size + off;
}

static int _read(const struct lfs_config *c, lfs_block_t block, lfs_off_t off, void *buffer, lfs_size_t size)
{
	PifLittlefs *p_owner = (PifLittlefs *)c->context;

	return (*p_owner->__p_ops->read)(p_owner->_p_context, _address(c, block, off), (uint8_t*)buffer, size) ?
			LFS_ERR_OK : LFS_ERR_IO;
}

static int _prog(const struct lfs_config *c, lfs_block_t block, lfs_off_t off, const void *buffer, lfs_size_t size)
{
	PifLittlefs *p_owner = (PifLittlefs *)c->context;

	return (*p_owner->__p_ops->program)(p_owner->_p_context, _address(c, block, off), (const uint8_t*)buffer, size) ?
			LFS_ERR_OK : LFS_ERR_IO;
}

static int _erase(const struct lfs_config *c, lfs_block_t block)
{
	PifLittlefs *p_owner = (PifLittlefs *)c->context;

	// A medium written in place has nothing to erase: littlefs programs over what is there.
	if (!p_owner->__p_ops->erase) return LFS_ERR_OK;
	return (*p_owner->__p_ops->erase)(p_owner->_p_context, _address(c, block, 0)) ? LFS_ERR_OK : LFS_ERR_IO;
}

static int _sync(const struct lfs_config *c)
{
	(void)c;

	// Every program is waited for before it returns, so nothing is left to flush.
	return LFS_ERR_OK;
}

BOOL pifLittlefs_Init(PifLittlefs *p_owner, PifContext *p_context, const PifLittlefsOps *p_ops, uint32_t base,
		uint32_t size, uint32_t block_size, uint16_t program_size, uint16_t cache_size)
{
	if (!p_owner || !p_ops || !p_ops->read || !p_ops->program) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	if (!cache_size) cache_size = program_size;
	// littlefs reads and programs a cache at a time, which has to hold whole program units and
	// has to divide a block.
	if (!program_size || !block_size || block_size % program_size || cache_size % program_size ||
			block_size % cache_size) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}
	// littlefs needs two blocks for its root directory and more for anything else.
	if (base % block_size || !size || size % block_size || size / block_size < 4) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifLittlefs));
	p_owner->_p_context = p_context;
	p_owner->_base = base;
	p_owner->_size = size;
	p_owner->__p_ops = p_ops;

	p_owner->cfg.context = p_owner;
	p_owner->cfg.read = _read;
	p_owner->cfg.prog = _prog;
	p_owner->cfg.erase = _erase;
	p_owner->cfg.sync = _sync;

	p_owner->cfg.read_size = program_size;
	p_owner->cfg.prog_size = program_size;
	p_owner->cfg.block_size = block_size;
	p_owner->cfg.block_count = size / block_size;
	p_owner->cfg.block_cycles = 500;
	p_owner->cfg.cache_size = cache_size;
	p_owner->cfg.lookahead_size = 32;
	return TRUE;
}

#endif  // PIF_USE_LITTLEFS
