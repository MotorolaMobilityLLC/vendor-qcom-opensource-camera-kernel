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
#ifndef __MOT_ACTUATOR_DEV_H__
#define __MOT_ACTUATOR_DEV_H__

#include "cam_debug_util.h"
#include "cam_cci_dev.h"
#include "mot_actuator_core.h"
#include "mot_actuator_policy.h"
#include "cam_sensor_io.h"
#include "cam_req_mgr_dev.h"
#include <cam_subdev.h>
#include <cam_sensor_cmn_header.h>


/*=================ACTUATOR HW INFO====================*/
#define DEVICE_NAME_LEN                  32
#define MAX_ACTUATOR_NUM                 4
#define LENS_MAX_STAGES                  10


/*=================ACTUATOR RUNTIME====================*/
#define VIBRATING_MAX_INTERVAL           2000//ms
#define PHONE_DROP_MAX_DURATION          5000//ms
#define PHONE_SHAKE_MAX_DURATION         1000//ms
#define PARK_LENS_MAX_STAGES             10
#define RESET_LENS_MAX_STAGES            10
#define LAUNCH_LENS_MAX_STAGES           LENS_MAX_STAGES


/*=================TYPE DEFINE=========================*/
typedef enum {
	MOT_ACTUATOR_INVALID,
	MOT_ACTUATOR_FIRST,
	MOT_ACTUATOR_DW9800 = MOT_ACTUATOR_FIRST,
	MOT_ACTUATOR_AK7377,
	MOT_ACTUATOR_AK7316,
	MOT_ACTUATOR_NUM,
} mot_actuator_type;

typedef enum {
	REGULATOR_IOVDD,
	REGULATOR_AFVDD,
	REGULATOR_NUM,
} mot_regulator_type;

typedef enum {
	MOT_DEVICE_VANTAGE,
	MOT_DEVICE_BLANC,
	MOT_DEVICE_WUKONG,
	MOT_DEVICE_NUM,
} mot_dev_type;

typedef struct {
	uint16_t kneePoint;
	uint16_t step;
} mot_park_lens_step;

typedef struct {
	uint16_t kneePoint;
	uint16_t step;
} mot_reset_lens_step;

typedef struct {
	uint16_t kneePoint;
	uint16_t step;
} mot_launch_lens_step;

typedef struct {
	struct cam_sensor_i2c_reg_setting *init_setting;
	struct cam_sensor_i2c_reg_setting *dac_setting;
} mot_actuator_settings;

typedef struct {
	bool launch_lens_needed;
	mot_launch_lens_step launch_lens_step[LENS_MAX_STAGES];
} mot_launch_lens;

typedef struct {
	mot_actuator_type actuator_type;
	uint16_t dac_pos;
	uint16_t init_pos;
	uint16_t cci_addr;
	uint16_t cci_dev;
	uint16_t cci_master;
	char *regulator_list[REGULATOR_NUM];
	uint32_t regulator_volt_uv[REGULATOR_NUM];
	bool park_lens_needed;
	bool reset_lens_needed;
	bool has_ois;
	mot_launch_lens launch_lens;
	uint16_t poweron_delay;//ms
} mot_actuator_hw_info;

typedef struct {
	mot_dev_type dev_type;
	uint16_t actuator_num;
	char dev_name[DEVICE_NAME_LEN];
	mot_actuator_hw_info actuator_info[MAX_ACTUATOR_NUM];
} mot_dev_info;

struct mot_actuator_ctrl_t {
	struct cam_subdev v4l2_dev_str;
	struct platform_device *pdev;
	char device_name[20];
	struct workqueue_struct *mot_actuator_wq;
	struct delayed_work delay_work;
	struct mutex actuator_lock;
	struct wakeup_source *actuator_wakelock;
};

enum mot_actuator_state_e {
	MOT_ACTUATOR_IDLE,
	MOT_ACTUATOR_INITED,
	MOT_ACTUATOR_STARTED,
	MOT_ACTUATOR_RELEASED
};

enum mot_actuator_scenario_e {
	MOT_ACTUATOR_SCENE_INVALID,
	MOT_ACTUATOR_VIB,
	MOT_ACTUATOR_LENS_DROP_PROTECT,
	MOT_ACTUATOR_LENS_SHAKE_PROTECT,
};

typedef struct {
	struct cam_sensor_cci_client client;
	struct camera_io_master io_master;
	struct regulator * regulators[REGULATOR_NUM];
	uint32_t safe_dac_pos;
} mot_actuator_runtime_type;

int32_t mot_ois_start_protection(struct device *device);
int32_t mot_ois_stop_protection(struct device *device);
int32_t mot_ois_handle_shut_down(struct device *device);
int32_t mot_ois_select_device_by_name(char *dev_name);

#endif
