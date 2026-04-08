/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef _CAM_IFE_CSID_LITE_1290_H_
#define _CAM_IFE_CSID_LITE_1290_H_

#include <linux/module.h>
#include "cam_ife_csid_dev.h"
#include "camera_main.h"
#include "cam_ife_csid_common.h"
#include "cam_ife_csid_hw_ver2.h"
#include "cam_irq_controller.h"
#include "cam_isp_hw_mgr_intf.h"

static int cam_ife_csid_lite_1290_override_cb(void *hw_info)
{
	struct cam_ife_csid_core_info     *core_info = (struct cam_ife_csid_core_info *)hw_info;
	struct cam_ife_csid_ver2_reg_info *csid_reg;
	struct cam_ife_csid_ver2_reg_info *base_reg;

	csid_reg = (struct cam_ife_csid_ver2_reg_info *)core_info->csid_reg;
	core_info->csid_reg = csid_reg->base;

	/*
	 * Call base (lite_common_reg_v1) override_cb if present.
	 * lite_common_reg_v1 has override_cb = NULL, so this is a no-op.
	 * Pattern is kept symmetric with non-lite 1290 for consistency.
	 * Note: there is no lite 1190 intermediate; lite 1290 is based
	 * directly on lite_common_reg_v1.
	 */
	base_reg = (struct cam_ife_csid_ver2_reg_info *)csid_reg->base;
	if (base_reg && base_reg->override_cb)
		base_reg->override_cb(hw_info);

	/* Override values over the base values */
	csid_reg = (struct cam_ife_csid_ver2_reg_info *)core_info->csid_reg;

	/* Add 1290 lite overrides here */

	return 0;
}

static struct cam_ife_csid_ver2_reg_info cam_ife_csid_lite_1290_reg_info = {
	.override_cb = cam_ife_csid_lite_1290_override_cb,
	.base = &cam_ife_csid_lite_common_reg_v1_reg_info,
};
#endif /* _CAM_IFE_CSID_LITE_1290_H_ */
