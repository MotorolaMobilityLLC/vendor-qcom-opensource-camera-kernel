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

	/* Override values over the base values */

	CAM_DBG(CAM_ISP, "v1290 tfe Override Complete!");
	return 0;
}

static struct cam_vfe_hw_info cam_tfe1290_hw_info = {
	.base          = &cam_tfe_common_reg_v1_hw_info,
	.override_cb   = cam_tfe1290_override_cb,
};

#endif /* _CAM_TFE1290_H_ */
