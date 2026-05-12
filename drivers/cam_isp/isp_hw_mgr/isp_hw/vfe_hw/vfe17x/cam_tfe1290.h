/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef _CAM_TFE1290_H_
#define _CAM_TFE1290_H_

#include "cam_tfe_common_reg_v1.h"

static int cam_tfe1290_override_cb(void *hw_info)
{
	struct cam_vfe_hw_info *base;
	struct cam_vfe_hw_info *vfe_hw_info;
	struct cam_vfe_bus_ver3_hw_info *bus_hw_info;
	int rc = 0;

	if (!hw_info) {
		CAM_ERR(CAM_ISP, "HW INFO is NULL");
		return -EINVAL;
	}

	vfe_hw_info = (struct cam_vfe_hw_info *)hw_info;
	if (!vfe_hw_info->base) {
		CAM_ERR(CAM_ISP, "no base found");
		return -EINVAL;
	}

	base = vfe_hw_info->base;
	if (base->override_cb) {
		rc = base->override_cb(base);
		if (rc) {
			CAM_ERR(CAM_ISP, "Base override callback failed: %d", rc);
			return rc;
		}
	}

	cam_vfe_core_copy_base_params(base, vfe_hw_info);
	if (!vfe_hw_info->bus_hw_info) {
		CAM_ERR(CAM_ISP, "bus_hw_info is NULL");
		return -EINVAL;
	}

	bus_hw_info = (struct cam_vfe_bus_ver3_hw_info *)vfe_hw_info->bus_hw_info;

	/* Override values over the base values */
	bus_hw_info->common_reg.capabilities |= CAM_VFE_COMMON_CAP_LAST_FRMHDR_LOCALID;

	if (TFE_BUS_CLIENT_PIXEL_RAW >= bus_hw_info->num_client) {
		CAM_ERR(CAM_ISP, "Invalid client index %d", TFE_BUS_CLIENT_PIXEL_RAW);
		return -EINVAL;
	}

	/* Update UBWC Supported Client mask for Bus Client 8 */
	bus_hw_info->ubwc_clients_mask |= BIT_ULL(TFE_BUS_CLIENT_PIXEL_RAW);

	/* Bus client 8 (PIXEL_RAW): TP_10 packer format is 1290-specific */
	bus_hw_info->bus_client_reg[TFE_BUS_CLIENT_PIXEL_RAW].supported_pack_formats |=
		BIT_ULL(PACKER_FMT_VER3_TP_10);

	CAM_DBG(CAM_ISP, "v1290 tfe Override Complete!");
	return 0;
}

static struct cam_vfe_hw_info cam_tfe1290_hw_info = {
	.base          = &cam_tfe_common_reg_v1_hw_info,
	.override_cb   = cam_tfe1290_override_cb,
};

#endif /* _CAM_TFE1290_H_ */
