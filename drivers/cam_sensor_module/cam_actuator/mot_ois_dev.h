/*
 * Copyright (C) 2026 Motorola Mobility LLC.
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 */
#ifndef __MOT_OIS_DEV_H__
#define __MOT_OIS_DEV_H__

#include "cam_debug_util.h"
#include "cam_cci_dev.h"
#include "mot_actuator_core.h"
#include "mot_actuator_policy.h"
#include "cam_sensor_io.h"
#include <cam_subdev.h>
#include <cam_sensor_cmn_header.h>


#define MAX_OIS_NUM                   4
#define INVALID_OIS_INDEX           (-1)


/*=================TYPE DEFINE=========================*/
typedef enum {
	MOT_OIS_DW9784,
	MOT_OIS_SEM1218S,
	MOT_OIS_DW9785,
	MOT_OIS_NUM,
} mot_ois_type;

typedef enum {
	MOT_DEVICE_VANTAGE,
	MOT_DEVICE_BLANC,
	MOT_DEVICE_WUKONG,
	MOT_DEVICE_NUM,
} mot_dev_type;

typedef enum {
       REGULATOR_IOVDD,
       REGULATOR_VCMVDD,
       REGULATOR_OISVDD,
       REGULATOR_NUM,
} mot_ois_regulator_type;

typedef int32_t (*mot_ois_ctrl_hdl)(struct device *device, uint32_t index);

typedef struct {
	mot_ois_type ois_type;
	uint16_t cci_addr; //7bit
	uint16_t cci_dev;
	uint16_t cci_master;
	char *regulator_list[REGULATOR_NUM];
	uint32_t regulator_min_volt_uv[REGULATOR_NUM];
	uint32_t regulator_max_volt_uv[REGULATOR_NUM];
	const char *ois_name;
	uint16_t af_safe_dac;
	bool is_af_drift_supported;
	mot_ois_ctrl_hdl start_func;
	mot_ois_ctrl_hdl stop_func;
	uint16_t power_delay;//ms
} mot_ois_hw_info;

typedef struct {
	mot_dev_type dev_type;
	uint16_t ois_num;
	const char *dev_name;
	mot_ois_hw_info ois_info[MAX_OIS_NUM];
} mot_dev_ois_info;

typedef struct {
	struct cam_sensor_cci_client client;
	struct camera_io_master io_master;
	struct regulator * regulators[REGULATOR_NUM];
	const char *ois_name;
	mot_ois_type ois_type;
} mot_ois_runtime_type;


static int32_t mot_ois_stop(struct device *device, uint32_t index);

static int32_t mot_ois_sem1218s_start(struct device *device, uint32_t index);
static int32_t mot_ois_dw9784_start(struct device *device, uint32_t index);
static int32_t mot_ois_dw9785_start(struct device *device, uint32_t index);

int32_t mot_ois_start_protection(struct device *device);
int32_t mot_ois_stop_protection(struct device *device);
int32_t mot_ois_handle_shut_down(struct device *device);
int32_t mot_ois_select_device_by_name(char *dev_name);

#endif
