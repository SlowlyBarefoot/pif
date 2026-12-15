// SPDX-License-Identifier: BSD-3-Clause
#include "core/pif_log.h"
#include "sensor/mag/pif_ak8963_spi.h"

#include <string.h>


BOOL pifAk8963Spi_Detect(PifSpiPort *p_port, PifContext *p_context)
{
	uint8_t data;
	PifSpiRegDevice *p_reg;

	p_reg = pifSpiDevice_Reg(pifSpiPort_TemporaryDevice(p_port, PIF_AK8963_SPI_HZ, SDT_REG, p_context));
	if (!p_reg) return FALSE;
	p_reg->iaddr_read_bit = PIF_AK8963_SPI_READ_BIT;

	if (!pifDeviceReg_ReadRegByte(&p_reg->reg, AK8963_REG_WIA, &data)) return FALSE;
	if (data != AK8963_WIA_CONST) return FALSE;
#ifndef PIF_NO_LOG
	pifLog_Printf(LT_INFO, "AK8963 Ident: %Xh", data);
#endif
	return TRUE;
}

BOOL pifAk8963Spi_Init(PifAk8963 *p_owner, PifId id, PifSpiPort *p_port, PifContext *p_context, PifImuSensor *p_imu_sensor)
{
	PifSpiRegDevice *p_reg;

	if (!p_owner || !p_port || !p_imu_sensor) {
		pif_error = E_INVALID_PARAM;
		return FALSE;
	}

	memset(p_owner, 0, sizeof(PifAk8963));

	p_reg = pifSpiDevice_Reg(pifSpiPort_AddDevice(p_port, PIF_ID_AUTO, PIF_AK8963_SPI_HZ, SDT_REG, p_context));
	if (!p_reg) return FALSE;
	p_reg->iaddr_read_bit = PIF_AK8963_SPI_READ_BIT;

	p_owner->_p_device = &p_reg->reg;

	if (!pifAk8963_Config(p_owner, id, p_imu_sensor)) goto fail;
	return TRUE;

fail:
	pifAk8963Spi_Clear(p_owner);
	return FALSE;
}

BOOL pifAk8963Spi_Clear(PifAk8963 *p_owner)
{
	PifSpiDevice *p_device = p_owner->_p_device ? (PifSpiDevice *)p_owner->_p_device->_p_context : NULL;

	if (p_device && !pifSpiPort_RemoveDevice(p_device->_p_port, p_device)) return FALSE;
	p_owner->_p_device = NULL;
	return TRUE;
}
