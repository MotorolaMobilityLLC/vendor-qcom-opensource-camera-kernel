/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef _CPP_HW_V1190_H_
#define _CPP_HW_V1190_H_

#include "cam_common_util.h"
#include "cam_cpp_top.h"
#include "cam_cpp_core.h"

static struct cam_cpp_top_viol_mod_desc cpp_v1190_top_err_desc[] = {
	{
		/* BIT(0) */
		.desc = "ccif_sim_monitor_image_y",
	},
	{
		/* BIT(1) */
		.desc = "ccif_sim_monitor_image_c",
	},
	{
		/* BIT(2) */
		.desc = "ccif_sim_monitor_image_stats_grid",
	},
	{
		/* BIT(3) */
		.desc = "ccif_sim_monitor_image_stats_frame",
	},
	{
		/* BIT(4) */
		.desc = "CLC_CROP_RND_CLAMP_Y",
	},
	{
		/* BIT(5) */
		.desc = "CLC_CROP_RND_CLAMP_C_0",
	},
	{
		/* BIT(6) */
		.desc = "CLC_CROP_RND_CLAMP_C_1",
	},
};

static struct cam_cpp_mod_irq_err_desc cpp_v1190_module_err_irq_desc[] = {
	{
		.bit_post = BIT(2),
		.desc = "RUP_UP is asserted when frame is not finished",
	},
	{
		.bit_post = BIT(3),
		.desc = "Grid size setting error",
	},
	{
		.bit_post = BIT(9),
		.desc = "Timeout error",
	},
	{
		.bit_post = BIT(10),
		.desc = "Idle is low when RUP_UP is asserted",
	},
	{
		.bit_post = BIT(11),
		.desc = "Grid data input error",
	},
	{
		.bit_post = BIT(12),
		.desc = "Image Y data input error",
	},
	{
		.bit_post = BIT(13),
		.desc = "Image UV data input error",
	},
};

static uint32_t cpp_v1190_top_debug_reg[] = {
	0x1420,
	0x1424,
	0x1428,
	0x1500,
};

static uint32_t cpp_v1190_top_core_debug_reg[] = {
	0x1480,
	0x1484,
	0x1488,
	0x148C,
	0x1490,
	0x1494,
};

static struct cam_cpp_top_debug_reg_info cpp_v1190_top_dbg_reg_info[
	ARRAY_SIZE(cpp_v1190_top_debug_reg)][8] = {
	{
		CAM_CLC_DBG_INFO(0, "bus_rd_0"),
		CAM_CLC_DBG_INFO(4, "bus_rd_1"),
		CAM_CLC_DBG_INFO(8, "bus_rd_2"),
		CAM_CLC_DBG_INFO(12, "bus_rd_3"),
		CAM_CLC_DBG_INFO(16, "reserved"),
		CAM_CLC_DBG_INFO(20, "reserved"),
		CAM_CLC_DBG_INFO(24, "reserved"),
		CAM_CLC_DBG_INFO(28, "reserved")
	},
	{
		CAM_CLC_DBG_INFO(0, "bus_wr_0"),
		CAM_CLC_DBG_INFO(4, "bus_wr_1"),
		CAM_CLC_DBG_INFO(8, "bus_wr_2"),
		CAM_CLC_DBG_INFO(12, "bus_wr_3"),
		CAM_CLC_DBG_INFO(16, "reserved"),
		CAM_CLC_DBG_INFO(20, "reserved"),
		CAM_CLC_DBG_INFO(24, "reserved"),
		CAM_CLC_DBG_INFO(28, "reserved")
	},
	{
		CAM_CLC_DBG_INFO(0, "clc_crop_rnd_clamp_y"),
		CAM_CLC_DBG_INFO(4, "clc_crop_rnd_clamp_c_0"),
		CAM_CLC_DBG_INFO(8, "clc_crop_rnd_clamp_c_1"),
		CAM_CLC_DBG_INFO(12, "reserved"),
		CAM_CLC_DBG_INFO(16, "reserved"),
		CAM_CLC_DBG_INFO(20, "reserved"),
		CAM_CLC_DBG_INFO(24, "reserved"),
		CAM_CLC_DBG_INFO(28, "reserved")
	},
	{
		CAM_CLC_DBG_INFO(32, "non_ccif_0"),
		CAM_CLC_DBG_INFO(32, "non_ccif_0"),
		CAM_CLC_DBG_INFO(32, "non_ccif_0"),
		CAM_CLC_DBG_INFO(32, "non_ccif_0"),
		CAM_CLC_DBG_INFO(32, "reserved"),
		CAM_CLC_DBG_INFO(32, "reserved"),
		CAM_CLC_DBG_INFO(32, "reserved"),
		CAM_CLC_DBG_INFO(32, "reserved"),
	},
};

static struct cam_cpp_top_reg_offset_cmn cpp_v1190_top_common = {
	.hw_version                 = 0x1000,
	.rst_cmd                    = 0x1108,
	.top_irq_status             = 0x110C,
	.top_irq_mask               = 0x1110,
	.top_irq_clear              = 0x1114,
	.top_irq_set                = 0x1118,
	.top_irq_cmd                = 0x111C,
	.clk_cfg0                   = 0x1200,
	.clk_cfg1                   = 0x1204,
	.top_core_cfg               = 0x1220,
	.violation_status           = 0x1240,
	.num_perf_counters          = 1,
	.perf_count_reg             = {
		{
			.perf_count_cfg         = 0x1280,
			.perf_always_count      = 0x1284,
			.perf_busy_count        = 0x1288,
			.perf_stall_count       = 0x128C,
			.perf_count_status      = 0x1290,
		},
	},
	.image_y_throttle_cfg       = 0x1320,
	.image_c_throttle_cfg       = 0x1324,
	.stats_grid_throttle_cfg    = 0x1328,
	.stats_frame_throttle_cfg   = 0x132C,
	.top_dbg_idle_status        = 0x1400,
	.top_dbg_cfg                = 0x1540,
	.top_dbg_idle_override      = 0x1550,
	.top_test_bus_ctrl          = 0x17A0,
	.top_test_bus_status        = 0x17B0,
	.num_top_debug_reg          = ARRAY_SIZE(cpp_v1190_top_debug_reg),
	.num_core_debug_reg         = ARRAY_SIZE(cpp_v1190_top_core_debug_reg),
	.top_debug                  = cpp_v1190_top_debug_reg,
	.core_debug                 = cpp_v1190_top_core_debug_reg,
	.caps                       = 0x0,
};

static struct cam_cpp_top_reg_values_cmn cpp_v1190_top_reg_values = {
	.cdm_wait_for_idle_bit   = BIT(2),
	.cdm_wait_for_wr_done    = BIT(1),
	.cdm_wait_for_rup_done   = BIT(0),
	.top_err_irq_mask        = 0x20,
	.mod_err_irq_mask        = BIT(2) | BIT(3) | BIT(9) | BIT(10) | BIT(11) | BIT(12) | BIT(13),
	.top_rst_done_mask       = 0x8,
	.top_cpp_irq_mask        = 0x4,
	.top_we_irq_mask         = 0x2,
	.top_rd_irq_mask         = 0x1,
	.rst_cmd                 = 0x1,
	.subscribe_irq_mask      = 0x2F,
	.global_clear_mask       = 0x1,
};

static struct cam_cpp_top_hw_info cpp_v1190_top_hw_info = {
	.common_reg           = &cpp_v1190_top_common,
	.common_values        = &cpp_v1190_top_reg_values,
	.num_top_errors       = ARRAY_SIZE(cpp_v1190_top_err_desc),
	.top_err_desc         = cpp_v1190_top_err_desc,
	.top_debug_reg_info   = &cpp_v1190_top_dbg_reg_info,
};

static struct cam_cpp_mod_reg_offset_cmn cpp_v1190_mod_common = {
	.mod_cpp_irq_status   = 0x1120,
	.mod_cpp_irq_mask     = 0x1124,
	.mod_cpp_irq_clear    = 0x1128,
	.mod_irq_set          = 0x112C,
	.mod_irq_cmd          = 0x1130,
	.hw_version           = 0x7000,
	.hw_status            = 0x7004,
	.intr_en              = 0x7008,
	.mod_cfg              = 0x7010,
	.ip_mode              = 0x7014,
	.first_frame_sel      = 0x7018,
	.image_size           = 0x701C,
	.grid_cnt             = 0x7020,
	.grid_size            = 0x7024,
	.output_bpp           = 0x7028,
	.image_fmt            = 0x7080,
	.tone_en              = 0x7800,
	.fstats_en            = 0x7804,
	.crop_pos             = 0x7808,
	.crop_size            = 0x780C,
	.debug_reg_0          = 0x7F0C,
};

static struct cam_cpp_mod_reg_values_cmn cpp_v1190_mod_cmn_values = {
	.mod_err_irq_mask  = BIT(2) | BIT(3) | BIT(9) | BIT(10) | BIT(11) | BIT(12) | BIT(13),
	.num_debug         = 12,
	.intr_en_mask      = 0xffff,
	.core_clear_mask   = 1,
	.core_set_mask     = 16,
};

static struct cam_cpp_mod_hw_info cpp_v1190_mod_hw_info = {
	.common_reg = &cpp_v1190_mod_common,
	.common_values = &cpp_v1190_mod_cmn_values,
	.num_module_errors = ARRAY_SIZE(cpp_v1190_module_err_irq_desc),
	.module_error_desc = cpp_v1190_module_err_irq_desc,
};

static struct cam_cpp_hw_info cpp_v1190_hw_info = {
	.top_hw_info = &cpp_v1190_top_hw_info,
	.mod_hw_info = &cpp_v1190_mod_hw_info,
};
#endif /* _CPP_HW_V1190_H_ */
