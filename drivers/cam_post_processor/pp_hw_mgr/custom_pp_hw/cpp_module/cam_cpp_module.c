// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <linux/slab.h>
#include "cam_cpp_module.h"
#include "cam_pp_hw_mgr_intf.h"
#include "cam_mem_mgr_api.h"

struct cam_cpp_module_data {
	void *cip_mod_hw_info;
	struct cam_hw_intf *hw_intf;
	struct cam_hw_soc_info *soc_info;
};

/*
 * Stub for HW deinit (power off sequence)
 *
 * This function will be invoked when the HW is being deinitialized
 *
 * @priv:      Refers to the module's private data, initialized at probe
 * @init_args: Refers to the deinit args, generally null
 * @arg_size:  Refers to the size of the deinit args, generally null
 *
 * Leave it empty if no additional handling is needed
 */
static int __cam_cpp_mod_deinit_hw(void *priv,
	void *deinit_args, uint32_t arg_size)
{
	return 0;
}

/*
 * Stub for HW init (power on sequence)
 *
 * This function will be invoked when the HW is being initialized
 *
 * @priv:      Refers to the module's private data, initialized at probe
 * @init_args: Refers to the init args, generally null
 * @arg_size:  Refers to the size of the init args, generally null
 *
 * Leave it empty if no additional handling is needed
 */
static int __cam_cpp_mod_init_hw(void *priv,
	void *init_args, uint32_t arg_size)
{
	return 0;
}

/*
 * Stub for processing specific commands
 *
 * This function will be invoked from the HW manager for any specific
 * cmd
 *
 * @priv:      Refers to the module's private data, initialized at probe
 * @cmd_type:  Refers to the cmd type that is expected to be processed
 * @cmd_args:  Refers to the args associated for that cmd type
 * @arg_size:  Refers to the size of cmd_args
 *
 * Example usage: On IRQ_BH if required specific debug registers can be read
 * Leave it empty if no additional handling is needed
 */
static int __cam_cpp_mod_process_cmd(
	void *priv, uint32_t cmd_type, void *cmd_args, uint32_t arg_size)
{
	switch (cmd_type) {
	case CAM_PP_HW_PROCESS_IRQ_BH:
		fallthrough;
	case CAM_PP_HW_QUERY_CAPS:
		fallthrough;
	default:
		break;
	};

	return 0;
}

/*
 * Stub for top half interrupt handler
 *
 * This function will be invoked when the module bit is set in the top
 * status register.
 *
 * @priv: Refers to the module's private data, initialized at probe
 * @data: Refers to the cam_pp_irq_th_data structure (defined in the HW
 *        interface header)
 *
 * At the minimum, implement the irq clear. Leave it empty if no additional
 * handling is needed
 */
static int __cam_cpp_mod_irq_top_half(void *priv, void *data)
{
	return 0;
}

/*
 * Stub for module initialize at probe
 *
 * This function will be invoked when the driver is probed
 *
 * @soc_info:        Refers to the HW's SOC info
 * @hw_intf:         Refers to HW intf ptr
 * @cip_mod_hw_info: Refers to module specific HW info
 * @mod_init:        Refers to module initialization parameters, to be used by top
 *
 * Leave it empty if no additional handling is needed
 */
int cam_cpp_module_init(
	struct cam_hw_soc_info *soc_info,
	struct cam_hw_intf *hw_intf, void *cip_mod_hw_info,
	struct cam_cpp_module **mod_init)
{
	struct cam_cpp_module *cpp_mod;
	struct cam_cpp_module_data *mod_data;

	cpp_mod = CAM_MEM_ZALLOC(sizeof(struct cam_cpp_module), GFP_KERNEL);
	if (!cpp_mod)
		return -ENOMEM;

	mod_data =  CAM_MEM_ZALLOC(sizeof(struct cam_cpp_module_data), GFP_KERNEL);
	if (!mod_data) {
		CAM_MEM_FREE(cpp_mod);
		return -ENOMEM;
	}

	mod_data->soc_info = soc_info;
	/* Common module struct */
	mod_data->cip_mod_hw_info = cip_mod_hw_info;
	mod_data->hw_intf = hw_intf;


	cpp_mod->module_data = (void *)mod_data;
	*mod_init = cpp_mod;

	cpp_mod->hw_ops.init = __cam_cpp_mod_init_hw;
	cpp_mod->hw_ops.deinit = __cam_cpp_mod_deinit_hw;
	cpp_mod->hw_ops.process_cmd = __cam_cpp_mod_process_cmd;
	cpp_mod->mod_th = __cam_cpp_mod_irq_top_half;

	return 0;
}

/*
 * Stub for module deinitialize at probe
 *
 * This function will be invoked when the driver is removed
 * @mod_init: Refers to module initialization parameters, that were previously setup
 *
 * Leave it empty if no additional handling is needed
 */
void cam_cpp_module_deinit(struct cam_cpp_module **mod_init)
{
	struct cam_cpp_module *cpp_mod = *mod_init;
	struct cam_cpp_module_data *mod_data = (struct cam_cpp_module_data *)cpp_mod->module_data;

	CAM_MEM_FREE(mod_data);
	CAM_MEM_FREE(cpp_mod);
}
