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
#include <linux/module.h>
#include <linux/firmware.h>
#include <linux/component.h>
#include <linux/kernel.h>
#include <uapi/linux/media.h>
#include <linux/clk.h>
#include <linux/clk-provider.h>
#include <linux/gpio.h>
#include <media/v4l2-dev.h>
#include <media/v4l2-ioctl.h>
#include <linux/regulator/consumer.h>
#include <linux/platform_device.h>
#include "cam_req_mgr_dev.h"
#include "linux/pm_wakeup.h"
#include "mot_ois_dev.h"


static int32_t mot_device_index = 0;
static mot_ois_runtime_type mot_ois_runtime[MAX_OIS_NUM];
static atomic_t ois_runtime_inited = ATOMIC_INIT(0);


static const mot_dev_ois_info mot_ois_dev_list[] = {
	//VANTAGE
	{
		.dev_type = MOT_DEVICE_VANTAGE,
#if defined(CONFIG_MOT_DRV_SHAKE_LENS_PROTECTION)
		.ois_num = 2,
#else
		.ois_num = 1,
#endif
		.dev_name = "vantage",
		.ois_info = {
			[0] = {
				.ois_name = "mot_sem1218s",
				.ois_type = MOT_OIS_SEM1218S,
				.cci_addr = 0x61,
				.cci_dev = 0x0,
				.cci_master = 0x0,
				.regulator_list = {"cam_iovdd", "cam_oisavdd_main", "cam_oisvdd_main"},
				.regulator_min_volt_uv = {1800000, 2900000, 3200000},
				.regulator_max_volt_uv = {1800000, 2900000, 3200000},
				.af_safe_dac = 0x0008,//Please conver to 12Bit DAC, and sem1218s's regsiter is little-endian
				.is_af_drift_supported = true,
				.start_func = mot_ois_sem1218s_start,
				.stop_func = mot_ois_stop,
				.power_delay = 4,
			},
			[1] = {
				.ois_name = "mot_dw9784_tele",
				.ois_type = MOT_OIS_DW9784,
				.cci_addr = 0x72,
				.cci_dev = 0x0,
				.cci_master = 0x1,
				.regulator_list = {"cam_iovdd", "pm8010_n_l5", "cam_oisvdd_tele"},
				.regulator_min_volt_uv = {1800000, 2800000, 2800000},
				.regulator_max_volt_uv = {1800000, 2800000, 2800000},
				.af_safe_dac = 0x2000,
				.is_af_drift_supported = false,
				.start_func = mot_ois_dw9784_start,
				.stop_func = mot_ois_stop,
				.power_delay = 6,
			},
		},
	},
	//BLANC
	{
		.dev_type = MOT_DEVICE_BLANC,
#if defined(CONFIG_MOT_DRV_SHAKE_LENS_PROTECTION)
                .ois_num = 2,
#else
                .ois_num = 1,
#endif
		.dev_name = "blanc",
		.ois_info = {
			[0] = {
				.ois_name = "mot_sem1218s",
				.ois_type = MOT_OIS_SEM1218S,
				.cci_addr = 0x61,
				.cci_dev = 0x0,
				.cci_master = 0x0,
				.regulator_list = {"cam_iovdd", "aw37004_2nd_ldo4", "cam_oisvdd_main"},
				.regulator_min_volt_uv = {1800000, 2900000, 3200000},
				.regulator_max_volt_uv = {1800000, 2900000, 3200000},
				.af_safe_dac = 0x0008,//Please conver to 12Bit DAC, and sem1218s's regsiter is little-endian
				.is_af_drift_supported = true,
				.start_func = mot_ois_sem1218s_start,
				.stop_func = mot_ois_stop,
				.power_delay = 4,
			},
			[1] = {
				.ois_name = "mot_dw9784_tele",
				.ois_type = MOT_OIS_DW9784,
				.cci_addr = 0x72,
				.cci_dev = 0x0,
				.cci_master = 0x1,
				.regulator_list = {"cam_iovdd", "ldo3", "ldo4"},
				.regulator_min_volt_uv = {1800000, 2800000, 2800000},
				.regulator_max_volt_uv = {1800000, 2800000, 2800000},
				.af_safe_dac = 0x2000,
				.is_af_drift_supported = false,
				.start_func = mot_ois_dw9784_start,
				.stop_func = mot_ois_stop,
				.power_delay = 6,
			},
		},
	},
	//wukong: main OIS
	{
		.dev_type = MOT_DEVICE_WUKONG,
#if defined(CONFIG_MOT_DRV_SHAKE_LENS_PROTECTION)
		.ois_num = 2,
#else
		.ois_num = 1,
#endif
		.dev_name = "wukong",
		.ois_info = {
			[0] = {
				.ois_name = "mot_sem1218s",
				.ois_type = MOT_OIS_SEM1218S,
				.cci_addr = 0x61,
				.cci_dev = 0x0,
				.cci_master = 0x0,
				.regulator_list = {"cam_iovdd_1p2", "cam_oisana_main", "cam_oisvdd_main"},
				.regulator_min_volt_uv = {1200000, 2900000, 3200000},
				.regulator_max_volt_uv = {1200000, 2900000, 3200000},
				.af_safe_dac = 0x0002,//Please conver to 12Bit DAC, and sem1218s's regsiter is little-endian
				.is_af_drift_supported = true,
				.start_func = mot_ois_sem1218s_start,
				.stop_func = mot_ois_stop,
				.power_delay = 6,
			},
			[1] = {
				.ois_name = "mot_dw9785_tele",
				.ois_type = MOT_OIS_DW9785,
				.cci_addr = 0x24,
				.cci_dev = 0x1,
				.cci_master = 0x0,
				.regulator_list = {"cam_iovdd_1p2", "cam_oisvdd_tele", "aw37004_2nd_ldo3"},
				.regulator_min_volt_uv = {1200000, 2800000, 2800000},
				.regulator_max_volt_uv = {1200000, 2800000, 2800000},
				.af_safe_dac = 0x2000,
				.is_af_drift_supported = false,
				.start_func = mot_ois_dw9785_start,
				.stop_func = mot_ois_stop,
				.power_delay = 10,
			},
		},
	},
};


/*---------------------- Begin: SEM1218S settings ------------------------------*/
static struct cam_sensor_i2c_reg_array mot_ois_init_sem1218s[] = {
	{0x0002, 0x00, 1},
};

static struct cam_sensor_i2c_reg_setting mot_sem1218s_ois_init_setting[] = {
	{
		.reg_setting = mot_ois_init_sem1218s,
		.size = ARRAY_SIZE(mot_ois_init_sem1218s),
		.addr_type = CAMERA_SENSOR_I2C_TYPE_WORD,
		.data_type = CAMERA_SENSOR_I2C_TYPE_BYTE,
	},
};
static struct cam_sensor_i2c_reg_array mot_ois_lock_center_sem1218s[] = {
	{0x0000, 0x01, 1},
	{0x0002, 0x03, 40}, // Delay increased to 40ms to meet SEM1218S timing requirements.
};

static struct cam_sensor_i2c_reg_setting mot_sem1218s_ois_lock_center_setting[] = {
	{
		.reg_setting = mot_ois_lock_center_sem1218s,
		.size = ARRAY_SIZE(mot_ois_lock_center_sem1218s),
		.addr_type = CAMERA_SENSOR_I2C_TYPE_WORD,
		.data_type = CAMERA_SENSOR_I2C_TYPE_BYTE,
	}
};

static struct cam_sensor_i2c_reg_array mot_ois_af_drift_sem1218s[] = {
	{0x0204, 0x0000, 0},
};

static struct cam_sensor_i2c_reg_setting mot_sem1218s_ois_af_drift_setting[] = {
	{
		.reg_setting = mot_ois_af_drift_sem1218s,
		.size = ARRAY_SIZE(mot_ois_af_drift_sem1218s),
		.addr_type = CAMERA_SENSOR_I2C_TYPE_WORD,
		.data_type = CAMERA_SENSOR_I2C_TYPE_WORD,
	}
};

static struct cam_sensor_i2c_reg_array mot_ois_gyro_deinit_sem1218s[] = {
        {0x0602, 0x00, 3}, // Delay increased to 3ms for gyro deinitialization on SEM1218S.
};

static struct cam_sensor_i2c_reg_setting mot_sem1218s_gyro_deinit_setting[] = {
        {
                .reg_setting = mot_ois_gyro_deinit_sem1218s,
                .size = ARRAY_SIZE(mot_ois_gyro_deinit_sem1218s),
                .addr_type = CAMERA_SENSOR_I2C_TYPE_WORD,
                .data_type = CAMERA_SENSOR_I2C_TYPE_WORD,
        }
};
/*---------------------- End: SEM1218S settings ------------------------------*/


/*---------------------- Begin: DW9784 settings ------------------------------*/
static struct cam_sensor_i2c_reg_array mot_ois_init_dw9784[] = {
	{0xD002, 0x0001, 4},
	{0xD001, 0x0001, 25},
	{0xEBF1, 0x56FA, 1},
	{0x72E3, 0x0000, 1},
};

static struct cam_sensor_i2c_reg_setting mot_dw9784_ois_init_setting[] = {
	{
		.reg_setting = mot_ois_init_dw9784,
		.size = ARRAY_SIZE(mot_ois_init_dw9784),
		.addr_type = CAMERA_SENSOR_I2C_TYPE_WORD,
		.data_type = CAMERA_SENSOR_I2C_TYPE_WORD,
	},
};
static struct cam_sensor_i2c_reg_array mot_ois_lock_center_dw9784[] = {
	{0x7012, 0x0001, 1},
	{0x7011, 0x0001, 1},
};

static struct cam_sensor_i2c_reg_setting mot_dw9784_ois_lock_center_setting[] = {
	{
		.reg_setting = mot_ois_lock_center_dw9784,
		.size = ARRAY_SIZE(mot_ois_lock_center_dw9784),
		.addr_type = CAMERA_SENSOR_I2C_TYPE_WORD,
		.data_type = CAMERA_SENSOR_I2C_TYPE_WORD,
	}
};

static struct cam_sensor_i2c_reg_array mot_ois_af_drift_dw9784[] = {
	{0x7070, 0x0000, 0},
};

static struct cam_sensor_i2c_reg_setting mot_dw9784_ois_af_drift_setting[] = {
	{
		.reg_setting = mot_ois_af_drift_dw9784,
		.size = ARRAY_SIZE(mot_ois_af_drift_dw9784),
		.addr_type = CAMERA_SENSOR_I2C_TYPE_WORD,
		.data_type = CAMERA_SENSOR_I2C_TYPE_WORD,
	}
};

static struct cam_sensor_i2c_reg_array mot_ois_gyro_deinit_dw9784[] = {
        {0x7017, 0x0002, 3},
};

static struct cam_sensor_i2c_reg_setting mot_dw9784_gyro_deinit_setting[] = {
        {
                .reg_setting = mot_ois_gyro_deinit_dw9784,
                .size = ARRAY_SIZE(mot_ois_gyro_deinit_dw9784),
                .addr_type = CAMERA_SENSOR_I2C_TYPE_WORD,
                .data_type = CAMERA_SENSOR_I2C_TYPE_WORD,
        }
};
/*---------------------- END: DW9784 settings ------------------------------*/


/*---------------------- Begin: DW9785 settings ------------------------------*/
static struct cam_sensor_i2c_reg_array mot_ois_init_dw9785[] = {
	{0xD002, 0x0001, 4},
	{0xDD03, 0x0002, 1},
	{0xDD04, 0x0002, 1},
};

static struct cam_sensor_i2c_reg_setting mot_dw9785_ois_init_setting[] = {
	{
		.reg_setting = mot_ois_init_dw9785,
		.size = ARRAY_SIZE(mot_ois_init_dw9785),
		.addr_type = CAMERA_SENSOR_I2C_TYPE_WORD,
		.data_type = CAMERA_SENSOR_I2C_TYPE_WORD,
	},
};
static struct cam_sensor_i2c_reg_array mot_ois_lock_center_dw9785[] = {
	{0x7012, 0x0001, 1},
	{0x7011, 0x0001, 1},
};

static struct cam_sensor_i2c_reg_setting mot_dw9785_ois_lock_center_setting[] = {
	{
		.reg_setting = mot_ois_lock_center_dw9785,
		.size = ARRAY_SIZE(mot_ois_lock_center_dw9785),
		.addr_type = CAMERA_SENSOR_I2C_TYPE_WORD,
		.data_type = CAMERA_SENSOR_I2C_TYPE_WORD,
	}
};

static struct cam_sensor_i2c_reg_array mot_ois_af_drift_dw9785[] = {
	{0x7070, 0x0000, 1},
};

static struct cam_sensor_i2c_reg_setting mot_dw9785_ois_af_drift_setting[] = {
	{
		.reg_setting = mot_ois_af_drift_dw9785,
		.size = ARRAY_SIZE(mot_ois_af_drift_dw9785),
		.addr_type = CAMERA_SENSOR_I2C_TYPE_WORD,
		.data_type = CAMERA_SENSOR_I2C_TYPE_WORD,
	}
};

static struct cam_sensor_i2c_reg_array mot_ois_gyro_deinit_dw9785[] = {
        {0x7017, 0x0002, 3},
};

static struct cam_sensor_i2c_reg_setting mot_dw9785_gyro_deinit_setting[] = {
        {
                .reg_setting = mot_ois_gyro_deinit_dw9785,
                .size = ARRAY_SIZE(mot_ois_gyro_deinit_dw9785),
                .addr_type = CAMERA_SENSOR_I2C_TYPE_WORD,
                .data_type = CAMERA_SENSOR_I2C_TYPE_WORD,
        }
};
/*---------------------- END: DW9785 settings ------------------------------*/


static int mot_ois_runtime_init(struct device *dev)
{
	int ois_idx;
	int regIdx;

	if (mot_device_index >= MOT_DEVICE_NUM) {
		CAM_ERR(CAM_OIS, "Device index overflow (idx: %d, max: %d", mot_device_index, MOT_DEVICE_NUM);
		return -1;
	}

	for (ois_idx = 0; ois_idx < mot_ois_dev_list[mot_device_index].ois_num; ois_idx++) {
		//Copy OIS type/name
		mot_ois_runtime[ois_idx].ois_type = mot_ois_dev_list[mot_device_index].ois_info[ois_idx].ois_type;
		mot_ois_runtime[ois_idx].ois_name = mot_ois_dev_list[mot_device_index].ois_info[ois_idx].ois_name;

		//Init CCI for OIS
		mot_ois_runtime[ois_idx].io_master.master_type = CCI_MASTER;
		mot_ois_runtime[ois_idx].io_master.cci_client = &mot_ois_runtime[ois_idx].client;
		mot_ois_runtime[ois_idx].client.sid = mot_ois_dev_list[mot_device_index].ois_info[ois_idx].cci_addr;
		mot_ois_runtime[ois_idx].client.cci_device = mot_ois_dev_list[mot_device_index].ois_info[ois_idx].cci_dev;
		mot_ois_runtime[ois_idx].client.cci_i2c_master = mot_ois_dev_list[mot_device_index].ois_info[ois_idx].cci_master;
		mot_ois_runtime[ois_idx].client.i2c_freq_mode = I2C_FAST_PLUS_MODE;

		CAM_DBG(CAM_OIS, "NO. %d OIS sid:%x, cci_device:%d, cci_i2c_master:%d",
			ois_idx, mot_ois_runtime[ois_idx].client.sid, mot_ois_runtime[ois_idx].client.cci_device,
			mot_ois_runtime[ois_idx].client.cci_i2c_master);

		//Init regulator
		for (regIdx = 0; regIdx < REGULATOR_NUM; regIdx++) {
			CAM_DBG(CAM_OIS, "Name:%s", mot_ois_dev_list[mot_device_index].ois_info[ois_idx].regulator_list[regIdx]);

			mot_ois_runtime[ois_idx].regulators[regIdx] = regulator_get(dev, mot_ois_dev_list[mot_device_index].ois_info[ois_idx].regulator_list[regIdx]);

			if (mot_ois_runtime[ois_idx].regulators[regIdx]  != NULL) {
				CAM_DBG(CAM_OIS, "REGULATOR GET SUCCESS:%p", mot_ois_runtime[ois_idx].regulators[regIdx]);
				regulator_set_voltage(mot_ois_runtime[ois_idx].regulators[regIdx],
					mot_ois_dev_list[mot_device_index].ois_info[ois_idx].regulator_min_volt_uv[regIdx],
					mot_ois_dev_list[mot_device_index].ois_info[ois_idx].regulator_max_volt_uv[regIdx]);
			} else {
				CAM_ERR(CAM_OIS, "OIS: %d, REGULATOR %d get failed!!!", ois_idx, regIdx);
				return -1;
			}
		}
	}

	atomic_set(&ois_runtime_inited, 1);

	return 0;
}

static void mot_ois_runtime_uinit(void)
{
	int ois_idx;
	int regIdx;

	if (atomic_read(&ois_runtime_inited) == 0) {
		CAM_ERR(CAM_OIS, "OIS has already been uninitialsed");
		return;
	}

	if (mot_device_index >= MOT_DEVICE_NUM) {
		CAM_ERR(CAM_OIS, "Device index overflow (idx: %d, max: %d", mot_device_index, MOT_DEVICE_NUM);
		return;
	}

	for (ois_idx = 0; ois_idx < mot_ois_dev_list[mot_device_index].ois_num; ois_idx++) {
		//Uninit regulator
		for (regIdx = 0; regIdx < REGULATOR_NUM; regIdx++) {
			CAM_DBG(CAM_OIS, "Name:%s", mot_ois_dev_list[mot_device_index].ois_info[ois_idx].regulator_list[regIdx]);
			regulator_put(mot_ois_runtime[ois_idx].regulators[regIdx]);
		}
	}

	atomic_set(&ois_runtime_inited, 0);

	return;
}

static int32_t mot_ois_power_on(struct device *dev, uint32_t index)
{
	int i;
	int ret = 0;
	uint16_t delayms;

	delayms = mot_ois_dev_list[mot_device_index].ois_info[index].power_delay;

	for (i = 0; i < REGULATOR_NUM; i++) {
		if (mot_ois_runtime[index].regulators[i] != NULL) {
			ret = regulator_enable(mot_ois_runtime[index].regulators[i]);
			if (ret) {
				CAM_ERR(CAM_OIS, "power on regulators[%d] failed, ret:%d", i,ret);
			}

			if (delayms > 0) {
				usleep_range(delayms*1000, (delayms+1)*1000);
			}
		}
	}

	CAM_INFO(CAM_OIS, "mot %s ois power on finished, ret %d", mot_ois_runtime[index].ois_name, ret);

	return ret;
}

static int32_t mot_ois_power_off(struct device *dev, uint32_t index)
{
	int i;
	int ret = 0;
	uint16_t delayms;

	delayms = mot_ois_dev_list[mot_device_index].ois_info[index].power_delay;

	for (i = 0; i < REGULATOR_NUM; i++) {
		if (mot_ois_runtime[index].regulators[i] != NULL) {
			ret = regulator_disable(mot_ois_runtime[index].regulators[i]);
			if (delayms > 0) {
				usleep_range(delayms*1000, (delayms+1)*1000);
			}
		}
	}

	CAM_INFO(CAM_OIS, "mot %s ois power off finished, ret %d", mot_ois_runtime[index].ois_name, ret);

	return ret;
}

static int32_t mot_ois_init_cci(uint32_t index)
{
	int32_t ret = 0,rc = 0;

	ret = camera_io_init(&mot_ois_runtime[index].io_master);
	if (ret != 0) {
		rc = camera_io_release(&mot_ois_runtime[index].io_master);
		CAM_ERR(CAM_OIS, "init cci failed!!! ret=%d,release rc=%d. try again!", ret, rc);

		/*delay 100ms and try again*/
		usleep_range(100000, 100100);

		ret = camera_io_init(&mot_ois_runtime[index].io_master);
		if (ret != 0) {
			rc = camera_io_release(&mot_ois_runtime[index].io_master);
			CAM_ERR(CAM_OIS, "try again init cci failed!!! ret=%d, release rc=%d", ret, rc);
		}
	}

	CAM_INFO(CAM_OIS, "mot %s ois init cci finished", mot_ois_runtime[index].ois_name);

	return ret;
}

static int32_t mot_ois_release_cci(uint32_t index)
{
	int32_t ret = 0;

	ret = camera_io_release(&mot_ois_runtime[index].io_master);
	if (ret != 0) {
		CAM_ERR(CAM_OIS, "release cci failed, ret=%d!!!", ret);
	}

	CAM_INFO(CAM_OIS, "mot %s ois release cci finished", mot_ois_runtime[index].ois_name);

	return ret;
}

static int32_t mot_ois_apply_settings(struct camera_io_master *io_master_info,
	struct cam_sensor_i2c_reg_setting *write_setting, uint32_t item_num)
{
	int32_t ret = 0;
	int32_t i;

	for (i = 0; i < item_num; i++) {
		write_setting[i].delay = write_setting[i].reg_setting->delay;
		ret = camera_io_dev_write(io_master_info, &write_setting[i]);
		if (ret < 0) {
			CAM_ERR(CAM_OIS, "apply settting failed, ret=%d!!!", ret);
			break;
		}
	}

	return ret;
}

static int32_t mot_ois_sem1218s_apply_af_drift(uint32_t index)
{
        // OIS AF drift register writing
        mot_sem1218s_ois_af_drift_setting[0].reg_setting[0].reg_data = mot_ois_dev_list[mot_device_index].ois_info[index].af_safe_dac;

        if (mot_ois_apply_settings(&mot_ois_runtime[index].io_master, mot_sem1218s_ois_af_drift_setting, ARRAY_SIZE(mot_sem1218s_ois_af_drift_setting)) < 0) {
                CAM_ERR(CAM_OIS, "AF drift write failed.");
                return -1;
        }

        CAM_DBG(CAM_OIS, "AF drift write success.");

        return 0;
}

static int32_t mot_ois_dw9784_apply_af_drift(uint32_t index)
{
	// OIS AF drift register writing
	mot_dw9784_ois_af_drift_setting[0].reg_setting[0].reg_data = mot_ois_dev_list[mot_device_index].ois_info[index].af_safe_dac;

	if (mot_ois_apply_settings(&mot_ois_runtime[index].io_master, mot_dw9784_ois_af_drift_setting, ARRAY_SIZE(mot_dw9784_ois_af_drift_setting)) < 0) {
		CAM_ERR(CAM_OIS, "AF drift write failed.");
		return -1;
	}

	CAM_DBG(CAM_OIS, "AF drift write success.");

	return 0;
}

static int32_t mot_ois_dw9785_apply_af_drift(uint32_t index)
{
	// OIS AF drift register writing
	mot_dw9785_ois_af_drift_setting[0].reg_setting[0].reg_data = mot_ois_dev_list[mot_device_index].ois_info[index].af_safe_dac;

	if (mot_ois_apply_settings(&mot_ois_runtime[index].io_master, mot_dw9785_ois_af_drift_setting, ARRAY_SIZE(mot_dw9785_ois_af_drift_setting)) < 0) {
		CAM_ERR(CAM_OIS, "AF drift write failed.");
		return -1;
	}

	CAM_DBG(CAM_OIS, "AF drift write success.");

	return 0;
}

static int32_t mot_ois_sem1218s_start(struct device *device, uint32_t index)
{
	/*
	  Key flow:
	  Power ON -> oisinitSettings -> OIS mode setting(Lock center)
	*/

	//Power ON
	CAM_DBG(CAM_OIS, "OIS protection power on OIS...");

	if (mot_ois_power_on(device, index) < 0) {
		CAM_ERR(CAM_OIS, "Power ON OIS failed.");
		goto error_exit;
	}

	//CCI init
	CAM_DBG(CAM_OIS, "OIS protection init CCI...");

	if (mot_ois_init_cci(index) < 0) {
		CAM_ERR(CAM_OIS, "Init OIS CCI failed.");
		goto error_exit;
	}
	usleep_range(10000,10010);

	//oisinitSettings
	CAM_DBG(CAM_OIS, "OIS protection preparing for init OIS...");

	if (mot_ois_apply_settings(&mot_ois_runtime[index].io_master, mot_sem1218s_ois_init_setting, ARRAY_SIZE(mot_sem1218s_ois_init_setting)) < 0) {
		CAM_ERR(CAM_OIS, "OIS init failed.");
		goto error_exit;
	}

	// OIS mode setting(Lock center)
	if (mot_ois_apply_settings(&mot_ois_runtime[index].io_master, mot_sem1218s_ois_lock_center_setting, ARRAY_SIZE(mot_sem1218s_ois_lock_center_setting)) < 0) {
		CAM_ERR(CAM_OIS, "OIS mode set failed.");
		goto error_exit;
	}

	if (mot_ois_dev_list[mot_device_index].ois_info[index].is_af_drift_supported == true) {
		if (mot_ois_sem1218s_apply_af_drift(index) < 0) {
			CAM_ERR(CAM_OIS, "af drift apply failed.");
			goto error_exit;
		}
		CAM_DBG(CAM_OIS, "AF drift is ready.");
	}

	CAM_INFO(CAM_OIS, "sem1218s OIS protection is ready.");

	return 0;

error_exit:
	return -1;
}

static int32_t mot_ois_dw9784_start(struct device *device, uint32_t index)
{
	/*
		Key flow:
		Power ON -> oisinitSettings -> OIS mode setting(Lock center)
	*/
	//Power ON
	CAM_DBG(CAM_OIS, "OIS protection power on OIS...");
	if (mot_ois_power_on(device, index) < 0) {
		CAM_ERR(CAM_OIS, "Power ON OIS failed.");
		goto error_exit;
	}

	//CCI init
	CAM_DBG(CAM_OIS, "OIS protection init CCI...");
	if (mot_ois_init_cci(index) < 0) {
		CAM_ERR(CAM_OIS, "Init OIS CCI failed.");
		goto error_exit;
	}
	usleep_range(10000,10010);

	//oisinitSettings
	CAM_DBG(CAM_OIS, "OIS protection preparing for init OIS...");
	if (mot_ois_apply_settings(&mot_ois_runtime[index].io_master, mot_dw9784_ois_init_setting, ARRAY_SIZE(mot_dw9784_ois_init_setting)) < 0) {
		CAM_ERR(CAM_OIS, "OIS init failed.");
		goto error_exit;
	}

	// OIS mode setting(Lock center)
	if (mot_ois_apply_settings(&mot_ois_runtime[index].io_master, mot_dw9784_ois_lock_center_setting, ARRAY_SIZE(mot_dw9784_ois_lock_center_setting)) < 0) {
		CAM_ERR(CAM_OIS, "OIS mode set failed.");
		goto error_exit;
	}

	if (mot_ois_dev_list[mot_device_index].ois_info[index].is_af_drift_supported == true) {
		if (mot_ois_dw9784_apply_af_drift(index) < 0) {
			CAM_ERR(CAM_OIS, "af drift apply failed.");
			goto error_exit;
		}
		CAM_DBG(CAM_OIS, "AF drift is ready.");
	}

	CAM_INFO(CAM_OIS, "dw9784 OIS protection is ready.");

	return 0;

error_exit:
	return -1;
}

static int32_t mot_ois_dw9785_start(struct device *device, uint32_t index)
{
	uint16_t reg_D004 = 0;
	uint32_t readVal = 0, rc = 0;

	/*
		Key flow:
		Power ON -> oisinitSettings -> OIS mode setting(Lock center)
	*/

	//Power ON
	CAM_DBG(CAM_OIS, "OIS protection power on OIS...");

	if (mot_ois_power_on(device, index) < 0) {
		CAM_ERR(CAM_OIS, "Power ON OIS failed.");
		goto error_exit;
	}

	//CCI init
	CAM_DBG(CAM_OIS, "OIS protection init CCI...");
	if (mot_ois_init_cci(index) < 0) {
		CAM_ERR(CAM_OIS, "Init OIS CCI failed.");
		goto error_exit;
	}
	usleep_range(10000,10010);

	//oisinitSettings
	CAM_DBG(CAM_OIS, "OIS protection preparing for init OIS...");
	if (mot_ois_apply_settings(&mot_ois_runtime[index].io_master, mot_dw9785_ois_init_setting, ARRAY_SIZE(mot_dw9785_ois_init_setting)) < 0) {
		CAM_ERR(CAM_OIS, "OIS init failed.");
		goto error_exit;
	}

	rc = camera_io_dev_read(&mot_ois_runtime[index].io_master, 0xD004, &readVal, CAMERA_SENSOR_I2C_TYPE_WORD, CAMERA_SENSOR_I2C_TYPE_WORD, false);
	if (!rc) {
		reg_D004 = (uint16_t)readVal;
	}

	if (reg_D004 == 0x9785)
		CAM_DBG(CAM_OIS, "DW9785 OIS init successfully.");
	else
		CAM_ERR(CAM_OIS, "DW9785 OIS init failed.");

	// OIS mode setting(Lock center)
	if (mot_ois_apply_settings(&mot_ois_runtime[index].io_master, mot_dw9785_ois_lock_center_setting, ARRAY_SIZE(mot_dw9785_ois_lock_center_setting)) < 0) {
		CAM_ERR(CAM_OIS, "OIS mode set failed.");
		goto error_exit;
	}

	if (mot_ois_dev_list[mot_device_index].ois_info[index].is_af_drift_supported == true) {
		if (mot_ois_dw9785_apply_af_drift(index) < 0) {
			CAM_ERR(CAM_OIS, "af drift apply failed.");
			goto error_exit;
		}
		CAM_DBG(CAM_OIS, "AF drift is ready.");
	}

	CAM_INFO(CAM_OIS, "DW9785 OIS protection is ready.");

	return 0;

error_exit:
	return -1;
}

static int32_t mot_ois_stop(struct device *dev, uint32_t index)
{
	if (!strcmp("mot_sem1218s", mot_ois_runtime[index].ois_name)) {
		if (mot_ois_apply_settings(&mot_ois_runtime[index].io_master, mot_sem1218s_gyro_deinit_setting, ARRAY_SIZE(mot_sem1218s_gyro_deinit_setting)) < 0) {
			CAM_ERR(CAM_OIS, "OIS deinit failed.");
			mot_ois_release_cci(index);
			return mot_ois_power_off(dev, index);
		}
	} else if (!strcmp("mot_dw9784_tele", mot_ois_runtime[index].ois_name)) {
		if (mot_ois_apply_settings(&mot_ois_runtime[index].io_master, mot_dw9784_gyro_deinit_setting, ARRAY_SIZE(mot_dw9784_gyro_deinit_setting)) < 0) {
			CAM_ERR(CAM_OIS, "OIS deinit failed.");
			mot_ois_release_cci(index);
			return mot_ois_power_off(dev, index);
		}
	} else if (!strcmp("mot_dw9785_tele", mot_ois_runtime[index].ois_name)) {
		if (mot_ois_apply_settings(&mot_ois_runtime[index].io_master, mot_dw9785_gyro_deinit_setting, ARRAY_SIZE(mot_dw9785_gyro_deinit_setting)) < 0) {
			CAM_ERR(CAM_OIS, "OIS deinit failed.");
			mot_ois_release_cci(index);
			return mot_ois_power_off(dev, index);
		}
	}

	//CCI release
	CAM_DBG(CAM_OIS, "OIS protection release CCI...");
	mot_ois_release_cci(index);

	return mot_ois_power_off(dev, index);
}

int32_t mot_ois_start_protection(struct device *device)
{
	int i;
	int32_t ret = 0;

	if (mot_device_index == INVALID_OIS_INDEX) {
		CAM_ERR(CAM_OIS, "OIS index is invalid.");
		return -1;
	}

	if (!device) {
		CAM_ERR(CAM_OIS, "device ptr is NULL.");
		return -1;
	}

	if (atomic_read(&ois_runtime_inited) == 0) {
		mot_ois_runtime_init(device);
	}

	for (i = 0; i < mot_ois_dev_list[mot_device_index].ois_num; i++) {
		if (mot_ois_dev_list[mot_device_index].ois_info[i].start_func) {
			ret = mot_ois_dev_list[mot_device_index].ois_info[i].start_func(device, i);
			if (ret < 0) {
				CAM_ERR(CAM_OIS, "OIS i %d start failed!(%d)", i, ret);
				break;
			}
		}
	}

	return ret;
}
EXPORT_SYMBOL(mot_ois_start_protection);

int32_t mot_ois_stop_protection(struct device *device)
{
	int i;
	int32_t ret = 0;

	if (mot_device_index == INVALID_OIS_INDEX) {
		CAM_ERR(CAM_OIS, "OIS index is invalid.");
		return -1;
	}

	if (!device) {
		CAM_ERR(CAM_OIS, "device ptr is NULL.");
		return -1;
	}

	if (atomic_read(&ois_runtime_inited) == 0) {
		mot_ois_runtime_init(device);
	}

	for (i = 0; i < mot_ois_dev_list[mot_device_index].ois_num; i++) {
		if (mot_ois_dev_list[mot_device_index].ois_info[i].stop_func) {
			ret = mot_ois_dev_list[mot_device_index].ois_info[i].stop_func(device, i);
			if (ret < 0) {
				CAM_ERR(CAM_OIS, "OIS i %d stop failed!(%d)", i, ret);
				break;
			}
		}
	}

	return ret;
}
EXPORT_SYMBOL(mot_ois_stop_protection);

int32_t mot_ois_handle_shut_down(struct device *device)
{
	if (mot_device_index == INVALID_OIS_INDEX) {
		CAM_ERR(CAM_OIS, "OIS index is invalid.");
		return -1;
	}

	mot_ois_runtime_uinit();

	return 0;
}
EXPORT_SYMBOL(mot_ois_handle_shut_down);

int32_t mot_ois_select_device_by_name(char *dev_name)
{
	int32_t i;
	int32_t dev_num = ARRAY_SIZE(mot_ois_dev_list);

	if (!dev_name) {
		CAM_ERR(CAM_OIS, "NULL DEVICE:%s", dev_name);
		return -1;
	}

	for (i = 0; i < dev_num; i++) {
		if (!strcmp(dev_name, mot_ois_dev_list[i].dev_name)) {
			mot_device_index = i;
			CAM_INFO(CAM_OIS, "Found device:%s, index:%d", dev_name, mot_device_index);
			break;
		}
	}

	if (i >= dev_num) {
		mot_device_index = INVALID_OIS_INDEX;
		CAM_ERR(CAM_OIS, "UNKNOWN DEVICE:%s", dev_name);
	}

	return 0;
}
EXPORT_SYMBOL(mot_ois_select_device_by_name);
