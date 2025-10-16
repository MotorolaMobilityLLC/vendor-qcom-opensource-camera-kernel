/* SPDX-License-Identifier: GPL-2.0-only
 *
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#ifndef _CAM_CPP_MODULE_H_
#define _CAM_CPP_MODULE_H_

#include "cam_hw_intf.h"

typedef int (*cam_cpp_irq_module_th)(void *priv, void *data);

struct cam_cpp_module {
	void *module_data;
	struct cam_hw_ops hw_ops;
	cam_cpp_irq_module_th mod_th;
};


/*
 * @brief: Holds irq error desc from post processor core
 *
 * @bitmask: Interrupt status bit postion for the corresponding err event
 * @desc: Error description
 */
struct cam_cpp_mod_irq_err_desc {
	uint32_t bitmask;
	uint8_t *desc;
};

/**
 * @brief : API to initialize any custom module specific ops
 */
int cam_cpp_module_init(struct cam_hw_soc_info *soc_info,
	struct cam_hw_intf *hw_intf, void *cip_mod_hw_info,
	struct cam_cpp_module **cpp_mod_init);

/**
 * @brief : API to deinitialize custom module specific ops
 */
void cam_cpp_module_deinit(struct cam_cpp_module **cpp_mod_init);
#endif /* _CAM_CPP_MODULE_H_ */
