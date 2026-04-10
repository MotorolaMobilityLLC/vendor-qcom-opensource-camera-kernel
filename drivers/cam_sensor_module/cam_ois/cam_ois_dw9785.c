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
 */

#include <linux/module.h>
#include <linux/firmware.h>
#include "cam_ois_core.h"
#include "cam_ois_soc.h"
#include "cam_sensor_util.h"
#include "cam_debug_util.h"
#include "cam_common_util.h"


#define FW_VER_CURR_ADDR                0x7001
#define DW9785_CHIP_ID                  0x9785
#define DW9785_GYRO_AUX                 0x7017
#define DW9785_SPI                      0x7020

#define PROG_MEM_SEL                    0x0020
/* flash checksum bit information */
#define FLASH_FW_CHECKSUM               0x0001
#define FLASH_DATA_X_CHECKSUM           0x0002
#define FLASH_PARAM_CHECKSUM            0x0004

/* fw download error code */
#define ERROR_PRODUCTID                 1
#define ERROR_FW_ERASE                  3
#define ERROR_FW_VALID                  4
#define ERROR_FW_DOWN_FMC               7
#define ERROR_RV_CHECKSUM               9
#define ERROR_FLASH_CHECKSUM            10

/* checksum */
#define FLASH_FW_CHECKSUM_OK            (FLASH_FW_CHECKSUM|FLASH_DATA_X_CHECKSUM|FLASH_PARAM_CHECKSUM)

#define MCS_SIZE_W                      32256    /* 31.5KB */
#define FW_VERSION_OFFSET               16124
#define FW_CHECKSUM_OFFSET              16126

#define START_ADDR                      0xDE04
#define FW_DATA_ADDR                    0xDE05
#define MCU_EN                          0xD001
#define DEVICE_RESET                    0xD002
#define IIC_CONFIG_1                    0xDD03
#define IIC_CONFIG_2                    0xDD04
#define PRODUCT_ID                      0xD004
#define CHIP_EN                         0xD000
#define CHECKSUM_STATUS                 0xD010
#define RV_STATUS                       0xD011
#define PROG_MEM_ADDR                   0xDE01
#define WAKE_UP_ADDR                    0xD01A
#define PROG_MEM_PROTECTION_RELEASE     0xDEA3
#define AUTO_PROGRAM_ERASE              0xDE06
#define FW_DATA_CHECKSUM                0x74FE
#define FMC_BUSY_CHECK                  0xDE00

#define AUTO_LOAD_DONE                  0xFF00
#define SPI_MASTER_MODE                 0x0000
#define GYRO_DEINIT_MODE                0x8002

typedef struct
{
	unsigned int driverIc;
	unsigned int size;
	const uint16_t *fwContentPtr;
	uint16_t version;
	uint16_t checksum;
} FirmwareContext;

static FirmwareContext g_dw9785FirmwareContext;

static int32_t dw9785_cci_write(struct camera_io_master * io_master_info, uint16_t reg, uint16_t val)
{
	int32_t rc = 0;
	struct cam_sensor_i2c_reg_array reg_setting;
	struct cam_sensor_i2c_reg_setting wr_setting;

	reg_setting.reg_addr = reg;
	reg_setting.reg_data = val;
	reg_setting.delay = 0;
	reg_setting.data_mask = 0;
	wr_setting.addr_type = CAMERA_SENSOR_I2C_TYPE_WORD;
	wr_setting.data_type = CAMERA_SENSOR_I2C_TYPE_WORD;
	wr_setting.reg_setting = &reg_setting;
	wr_setting.size = 1;
	wr_setting.delay = 0;
	rc = camera_io_dev_write(io_master_info, &wr_setting);
	return rc;
}

static int32_t dw9785_cci_read(struct camera_io_master * io_master_info, uint16_t reg, uint16_t *val)
{
	int32_t rc = 0;
	uint32_t regVal = 0;
	rc = camera_io_dev_read(io_master_info, reg, &regVal, CAMERA_SENSOR_I2C_TYPE_WORD, CAMERA_SENSOR_I2C_TYPE_WORD, false);
	if (!rc) {
		*val = (uint16_t)regVal;
	}
	return rc;
}

static int32_t dw9785_cci_read_u32(struct camera_io_master * io_master_info, uint16_t reg, uint32_t *val)
{
        int32_t rc = 0;
        uint32_t regVal = 0;
        rc = camera_io_dev_read(io_master_info, reg, &regVal, CAMERA_SENSOR_I2C_TYPE_WORD, CAMERA_SENSOR_I2C_TYPE_DWORD, false);
        if (!rc) {
                *val = (uint32_t)regVal;

                CAM_INFO(CAM_OIS, "regVal 0x%x, val 0x%x", regVal, *val);
        }
        return rc;
}

static void dw9785_delay_ms(uint32_t ms)
{
	if (ms > 20) {
		msleep(ms);
	} else {
		usleep_range(ms*1000, ms*1000+10);
	}

	return;
}

static int dw9785_wait_check_register(struct camera_io_master * io_master_info, unsigned short reg, unsigned short ref, unsigned short read_cycle, unsigned short wait_delay)
{
	unsigned short r_data;
	int i;

	for (i = 0; i < read_cycle; i++) {
		dw9785_cci_read(io_master_info, reg, &r_data);
		if (r_data == ref) {
			CAM_DBG(CAM_OIS, "[wait_check_register] pass (addr : 0x%04X, data : 0x%04X, cnt: %d, delay: %dms)", reg, r_data, i, i * wait_delay);
			return 0;
		}
		dw9785_delay_ms(wait_delay);
	}

	CAM_ERR(CAM_OIS, "[wait_check_register] fail (addr : 0x%04X, data : 0x%04X, cnt: %d, time: %dms)", reg, r_data, read_cycle, read_cycle * wait_delay);

	return -1;
}

#ifdef CONFIG_MOT_DRV_OIS_DEINIT
void dw9785_deinit_gyro(struct camera_io_master * io_master_info)
{
	uint16_t spi_reg = 0;
	uint16_t gyro_aux_reg = 0;

	dw9785_cci_read(io_master_info, DW9785_SPI, &spi_reg);
	dw9785_cci_read(io_master_info, DW9785_GYRO_AUX, &gyro_aux_reg);

	CAM_INFO(CAM_OIS, "[dw9785_deinit_gyro] spi_reg=0x%04X, gyro_aux_reg=0x%04X", spi_reg, gyro_aux_reg);

	//SPI Master mode
	if (spi_reg == SPI_MASTER_MODE)
	{
		dw9785_cci_write(io_master_info, DW9785_GYRO_AUX, 0x0002);
		dw9785_delay_ms(3);

		dw9785_cci_read(io_master_info, DW9785_GYRO_AUX, &gyro_aux_reg);

		if (gyro_aux_reg == GYRO_DEINIT_MODE)
		{
			CAM_INFO(CAM_OIS, "[dw9785_deinit_gyro] Gyro deinit success, gyro_aux_reg: 0x%04X ", gyro_aux_reg);
		}
		else
		{
			CAM_ERR(CAM_OIS, "[dw9785_deinit_gyro] Gyro deinit failed, gyro_aux_reg: 0x%04X ", gyro_aux_reg);
		}
	}
}
#endif

static void dw9785_mcu_disable(struct camera_io_master * io_master_info)
{
	CAM_DBG(CAM_OIS, "[dw9785_mcu_disable]");
	dw9785_cci_write(io_master_info, MCU_EN, 0x0000);
}

static int dw9785_mcu_enable(struct camera_io_master * io_master_info)
{
	unsigned short product_id = 0;

	dw9785_cci_read(io_master_info, PRODUCT_ID, &product_id); /* mcu enable */
	dw9785_delay_ms(1); /* wait for fw initialize */

	if (product_id == DW9785_CHIP_ID) {
		CAM_DBG(CAM_OIS, "[dw9785_mcu_enable] pass");
		return 0;
	} else {
		CAM_DBG(CAM_OIS, "[dw9785_mcu_enable] fail");
		return -1;
	}
}

static void dw9785_wakeup(struct camera_io_master * io_master_info)
{
	CAM_DBG(CAM_OIS, "[dw9785_wakeup]");
	dw9785_cci_write(io_master_info, WAKE_UP_ADDR, 0x0001); /* wake up in sleep mode */
}

static void dw9785_deep_sleep(struct camera_io_master * io_master_info)
{
	CAM_DBG(CAM_OIS, "[dw9785_deep_sleep] : chip disable");
	dw9785_cci_write(io_master_info, CHIP_EN, 0x0000); /* chip_en : disable */
	dw9785_delay_ms(1);
}

static void dw9785_device_reset(struct camera_io_master * io_master_info)
{
	CAM_DBG(CAM_OIS, "[dw9785_device_reset] : sleep");
	dw9785_cci_write(io_master_info, DEVICE_RESET, 0x0001);
	dw9785_delay_ms(4);
	dw9785_cci_write(io_master_info, IIC_CONFIG_1, 0x0002); /* I2C SDA strength x1 */
	dw9785_cci_write(io_master_info, IIC_CONFIG_2, 0x0002); /* I2C SDA strength x1 */
}

static void dw9785_ois_reset(struct camera_io_master * io_master_info)
{
	CAM_DBG(CAM_OIS, "[dw9785_ois_reset] start");
	dw9785_device_reset(io_master_info);
	dw9785_mcu_enable(io_master_info);
	CAM_DBG(CAM_OIS, "[dw9785_ois_reset] done : standby");
}

static unsigned short dw9785_product_id_check(struct camera_io_master * io_master_info)
{
	unsigned short product_id;
	dw9785_cci_read(io_master_info, PRODUCT_ID, &product_id); /* Product ID can be confirmed by reading address 0xD016. */

	CAM_DBG(CAM_OIS, "[dw9785_product_id_check] product_id(0x%04X) : 0x%04X", PRODUCT_ID, product_id);
	return product_id;
}

static int dw9785_ready_check(struct camera_io_master * io_master_info)
{
	unsigned short reg_flash_checksum_status;
	unsigned short reg_rv_checksum_status;

	CAM_DBG(CAM_OIS, "[dw9785_ready_check] start");

	dw9785_ois_reset(io_master_info);

	/* check product id*/
	if(dw9785_product_id_check(io_master_info) != DW9785_CHIP_ID) {
		CAM_ERR(CAM_OIS, "[dw9785_ready_check] product id - error");
		return ERROR_PRODUCTID;
	}
	CAM_DBG(CAM_OIS, "[dw9785_ready_check] product id : DW9785_CHIP_ID - pass");

	/* steps to check fw, param, x_data checksum */
	dw9785_cci_read(io_master_info, CHECKSUM_STATUS, &reg_flash_checksum_status);
	if(!((reg_flash_checksum_status & FLASH_FW_CHECKSUM_OK) == FLASH_FW_CHECKSUM_OK)) {
		CAM_ERR(CAM_OIS, "[dw9785_ready_check] fw flash checksum : 0x%04x - error (0x%04x != 0x%04x)", reg_flash_checksum_status,reg_flash_checksum_status & FLASH_FW_CHECKSUM_OK, FLASH_FW_CHECKSUM_OK);
		return ERROR_FLASH_CHECKSUM;
	}
	CAM_DBG(CAM_OIS, "[dw9785_ready_check] flash checksum : 0x%04x - pass", reg_flash_checksum_status);

	/* steps to check whether auto_read is working */
	dw9785_cci_read(io_master_info, RV_STATUS, &reg_rv_checksum_status);
	if(reg_rv_checksum_status != AUTO_LOAD_DONE) {
		CAM_ERR(CAM_OIS, "[dw9785_ready_check] rv checksum : 0x%04x - fail", reg_rv_checksum_status);
		return ERROR_RV_CHECKSUM;
	}
	CAM_DBG(CAM_OIS, "[dw9785_ready_check] rv checksum : 0x%04x - pass", reg_rv_checksum_status);

	CAM_DBG(CAM_OIS, "[dw9785_ready_check] finish");

	return 0;
}

static void dw9785_prog_pt_off(struct camera_io_master * io_master_info)
{
	CAM_DBG(CAM_OIS, "[dw9785_prog_pt_off]");
	dw9785_cci_write(io_master_info, PROG_MEM_PROTECTION_RELEASE, 0xAFDA); /* release prog protection */
	dw9785_delay_ms(1);
}

static int dw9785_fw_eflash_erase(struct camera_io_master * io_master_info)
{
	CAM_DBG(CAM_OIS, "[dw9785_fw_eflash_erase] start");
	CAM_DBG(CAM_OIS, "[dw9785_fw_eflash_erase] prog_auto_erase Run");
	dw9785_cci_write(io_master_info, AUTO_PROGRAM_ERASE, 0x0002); /* Auto-Program Area Erase */
	dw9785_delay_ms(36);

	if(dw9785_wait_check_register(io_master_info, FMC_BUSY_CHECK, 0x0000, 3, 30) != 0){
		CAM_ERR(CAM_OIS, "[dw9785_fw_eflash_erase] fail");
		return ERROR_FW_ERASE;
	}
	CAM_DBG(CAM_OIS, "[dw9785_fw_eflash_erase] finish");
	return 0;
}

static int dw9785_fw_checksum_check(struct camera_io_master * io_master_info)
{
	/*
	flash_checksum_status : 0xD010
	Bit [0]: fw checksum error
	Bit [1]: data-x checksum status
	Bit [2]: param checksum error
	*/
	uint32_t reg_fw_checksum; /* 0x74FE */
	unsigned short reg_flash_checksum_status; /* 0xD010 */
	unsigned short reg_rv_checksum_status; /* 0xD011 */

	dw9785_cci_read_u32(io_master_info, FW_DATA_CHECKSUM, &reg_fw_checksum);

	dw9785_cci_read(io_master_info, CHECKSUM_STATUS, &reg_flash_checksum_status);
	dw9785_cci_read(io_master_info, RV_STATUS, &reg_rv_checksum_status);

	CAM_DBG(CAM_OIS, "[dw9785_fw_checksum] fw checksum(0x74FE) : 0x%08X", reg_fw_checksum);

	if(reg_rv_checksum_status == AUTO_LOAD_DONE){
		CAM_DBG(CAM_OIS, "[dw9785_fw_checksum_check] read_verification_checksum : 0x%04X - pass", reg_rv_checksum_status);
	} else {
		CAM_ERR(CAM_OIS, "[dw9785_fw_checksum_check] read_verification_checksum : 0x%04X - fail", reg_rv_checksum_status);
		return ERROR_RV_CHECKSUM;
	}

	if((reg_flash_checksum_status & FLASH_FW_CHECKSUM_OK) == FLASH_FW_CHECKSUM_OK)
	{
		CAM_DBG(CAM_OIS, "[dw9785_fw_checksum_check] flash_checksum(0x%04X) : 0x%04X - pass", CHECKSUM_STATUS, reg_flash_checksum_status);
	} else {
		if (!((reg_flash_checksum_status & FLASH_FW_CHECKSUM) == FLASH_FW_CHECKSUM))
			CAM_ERR(CAM_OIS, "[dw9785_fw_checksum_check] fw flash checksum(bit[0]) : 0x%04X - error", reg_flash_checksum_status);

		if (!((reg_flash_checksum_status & FLASH_DATA_X_CHECKSUM) == FLASH_DATA_X_CHECKSUM))
			CAM_ERR(CAM_OIS, "[dw9785_fw_checksum_check] data_X flash checksum(bit[1]) : 0x%04X - error", reg_flash_checksum_status);

		if (!((reg_flash_checksum_status & FLASH_PARAM_CHECKSUM) == FLASH_PARAM_CHECKSUM))
			CAM_ERR(CAM_OIS, "[dw9785_fw_checksum_check] param flash checksum(bit[2]) : 0x%04X - error", reg_flash_checksum_status);

		return ERROR_FLASH_CHECKSUM;
	}

	return 0;
}

static int dw9785_prepare_fw_download(struct camera_io_master * io_master_info)
{
	unsigned short FMC;

	/* step 1: MCU Disable (sleep mode)*/
	dw9785_mcu_disable(io_master_info);
	dw9785_wakeup(io_master_info);

	/* step 2: prog mem protection off */
	dw9785_prog_pt_off(io_master_info);

	/* step 3: erase flash fw area */
	if(dw9785_fw_eflash_erase(io_master_info) != 0)
		return ERROR_FW_ERASE;

	/* step 4: FMC register check */
	dw9785_cci_write(io_master_info, PROG_MEM_ADDR, PROG_MEM_SEL); /* FMC block FW select */
	dw9785_delay_ms(1);
	dw9785_cci_read(io_master_info, PROG_MEM_ADDR, &FMC);

	if (FMC != PROG_MEM_SEL)
	{
		CAM_ERR(CAM_OIS, "[dw9785_download_fw] fmc register value 1st warning : %04x", FMC);
		dw9785_cci_write(io_master_info, PROG_MEM_ADDR, PROG_MEM_SEL);
		dw9785_delay_ms(1);
		FMC = 0;

		dw9785_cci_read(io_master_info, PROG_MEM_ADDR, &FMC);
		if (FMC != 0)
		{
			CAM_ERR(CAM_OIS, "[dw9785_download_fw] 2nd fmc register value 2nd warning : %04x", FMC);
			CAM_ERR(CAM_OIS, "[dw9785_download_fw] stop f/w download");
			return ERROR_FW_DOWN_FMC;
		}
	}

	return 0;
}

static int dw9785_check_fw_download(struct camera_io_master * io_master_info, const uint8_t *fwData, uint32_t fwSize, uint8_t *download_fw_check)
{
	uint8_t ret;
	uint8_t needDownload = 0;
	uint8_t err_Ready = 0;
	uint16_t fw_version_current = 0;
	uint16_t fw_version_latest = 0;

	if (io_master_info == NULL) {
		CAM_ERR(CAM_OIS, "FATAL: OIS CCI context error!!!");
		return -1;
	}

	if (fwData == NULL || fwSize < FW_VERSION_OFFSET*sizeof(uint16_t)) {
		CAM_ERR(CAM_OIS, "FATAL: firmware buffer(%p) is NULL or size(%d) abnormal!!!", fwData, fwSize);
		return -1;
	}

	g_dw9785FirmwareContext.driverIc = DW9785_CHIP_ID;
	g_dw9785FirmwareContext.fwContentPtr = (const uint16_t *)fwData;
	g_dw9785FirmwareContext.size = fwSize;
	g_dw9785FirmwareContext.version = *(g_dw9785FirmwareContext.fwContentPtr+FW_VERSION_OFFSET);
	g_dw9785FirmwareContext.version = ((g_dw9785FirmwareContext.version << 8) & 0xff00) |
	                                  ((g_dw9785FirmwareContext.version >> 8) & 0xff);
	g_dw9785FirmwareContext.checksum = *(g_dw9785FirmwareContext.fwContentPtr+FW_CHECKSUM_OFFSET);
	g_dw9785FirmwareContext.checksum = ((g_dw9785FirmwareContext.checksum << 8) & 0xff00) |
	                                   ((g_dw9785FirmwareContext.checksum >> 8) & 0xff);

	err_Ready = dw9785_ready_check(io_master_info);

	if (err_Ready == ERROR_PRODUCTID) {
		CAM_ERR(CAM_OIS, "[dw9785_download_open_camera] dw9785_ready_check result : failed to check the product_id(DW9785_CHIP_ID)");
		CAM_ERR(CAM_OIS, "[dw9785_download_open_camera] stop the dw9785 ic boot operation");
		dw9785_deep_sleep(io_master_info);
		return -1;
	} else if (err_Ready == ERROR_FLASH_CHECKSUM) {
		/* it works when the function is enabled in dw9785_ready_check() */
		needDownload = 1;
		CAM_DBG(CAM_OIS, "[dw9785_download_open_camera] dw9785_ready_check result : The firmware checksum check of the flash memory failed.");
	} else if (err_Ready == ERROR_RV_CHECKSUM) {
		/* it works when the function is enabled in dw9785_ready_check() */
		needDownload = 1;
		CAM_DBG(CAM_OIS, "[dw9785_download_open_camera] dw9785_ready_check result : rv checksum failed");
	} else if (err_Ready == ERROR_FW_VALID) {
		/* it works when the function is enabled in dw9785_ready_check() */
		needDownload = 1;
		CAM_DBG(CAM_OIS, "[dw9785_download_open_camera] dw9785_ready_check result : firmware version check failed");
		CAM_INFO(CAM_OIS, "[dw9785_download_open_camera] update to latest firmware");
	}

	dw9785_cci_read(io_master_info, FW_VER_CURR_ADDR, &fw_version_current);
	fw_version_latest = g_dw9785FirmwareContext.version; /*Firmware version read from file content.*/

	CAM_INFO(CAM_OIS, "[dw9785] fw_version_current = 0x%x, fw_version_latest = 0x%x",
		              fw_version_current, fw_version_latest);

	/* download firmware, check if need update, download firmware to flash */
	if (needDownload || ((fw_version_current & 0xFFFF) < (fw_version_latest & 0xFFFF))) {
		needDownload = 1;

		CAM_INFO(CAM_OIS, "[dw9785] start flash download:: size:%d, version:0x%x needDownload %d",
		                 g_dw9785FirmwareContext.size, g_dw9785FirmwareContext.version, needDownload);

		ret = dw9785_prepare_fw_download(io_master_info);
		CAM_INFO(CAM_OIS, "[dw9785] flash download::vendor_dw9785");
		if (ret != 0) {
			dw9785_deep_sleep(io_master_info);
			CAM_ERR(CAM_OIS, "[dw9785] firmware download error, ret = 0x%x", ret);
			CAM_ERR(CAM_OIS, "[dw9785] change dw9785 state to shutdown mode");
			return -1;
		}
	} else {
		CAM_INFO(CAM_OIS, "[dw9785] ois firmware version is updated, skip download");
	}

	*download_fw_check = needDownload;
	return 0;
}

static void dw9785_post_firmware_download(struct camera_io_master * io_master_info)
{
	if (dw9785_wait_check_register(io_master_info, FMC_BUSY_CHECK, 0x0000, 30, 100) == 0) {
		CAM_INFO(CAM_OIS, "[dw9785_download_fw] sequential write done");
	} else {
		CAM_ERR(CAM_OIS, "[dw9785] FMC busy error");
	}

	/* step 6: memory load from sram */
	dw9785_ois_reset(io_master_info);

	/* step 7: check fw_checksum */
	if(dw9785_fw_checksum_check(io_master_info) == 0)
	{
		CAM_INFO(CAM_OIS, "[dw9785_download_fw] fw download success.");
		CAM_INFO(CAM_OIS, "[dw9785_download_fw] finish");
	} else {
		CAM_ERR(CAM_OIS, "[dw9785_download_fw] fw download cheksum fail.");
		dw9785_deep_sleep(io_master_info);
	}
}

int32_t dw9785_fw_update(struct cam_ois_ctrl_t *o_ctrl, const struct firmware *fw)
{
	uint16_t                           total_bytes = 0;
	uint8_t                            *ptr = NULL;
	int32_t                            rc = 0, total_idx, packet_idx, i;
	uint32_t                           txn_data_size, txn_regsetting_size;
	struct cam_sensor_i2c_reg_setting  i2c_reg_setting;
	void                               *vaddr = NULL;

	int fw_type               = CAMERA_SENSOR_I2C_TYPE_WORD;
	uint8_t download_fw_check = 0;

	rc = dw9785_check_fw_download(&(o_ctrl->io_master_info), fw->data, fw->size, &download_fw_check);
	if (0 != rc) {
		CAM_ERR(CAM_OIS, "dw9785 firmware download check error, rc %d", rc);
		return rc;
	}

	if (download_fw_check == 0) {
		CAM_INFO(CAM_OIS, "dw9785 firmware download skip");
		return 0;
	}

	CAM_INFO(CAM_OIS, "dw9785 Firmware download started.");

	total_bytes               = fw->size; // 32256 Byte
	txn_data_size             = 64;
	i2c_reg_setting.addr_type = CAMERA_SENSOR_I2C_TYPE_WORD;
	i2c_reg_setting.data_type = CAMERA_SENSOR_I2C_TYPE_WORD;
	i2c_reg_setting.delay     = 0;

	txn_regsetting_size       = sizeof(struct cam_sensor_i2c_reg_array) * txn_data_size;
	vaddr = vmalloc(txn_regsetting_size);
	if (!vaddr) {
		CAM_ERR(CAM_OIS, "dw9785 Failed in allocating i2c_array");
		return -ENOMEM;
	}

	CAM_INFO(CAM_OIS, "dw9785 FW size: %d, addr_type: %d, data_type: %d, chunck: %d, fw_type:%d",
				total_bytes,
				i2c_reg_setting.addr_type,
				i2c_reg_setting.data_type,
				txn_data_size,
				fw_type);

	i2c_reg_setting.reg_setting = (struct cam_sensor_i2c_reg_array *) (vaddr);

	for (i = 0, total_idx = 0, ptr = (uint8_t *)fw->data; (total_idx < total_bytes) && (i < total_bytes); i += txn_data_size) {
		for (packet_idx = 0;
			(packet_idx < (txn_data_size/fw_type)) && (total_idx + (packet_idx*fw_type) < total_bytes);
			packet_idx ++, ptr += fw_type)
		{
			i2c_reg_setting.reg_setting[packet_idx].reg_addr = FW_DATA_ADDR + packet_idx;
			i2c_reg_setting.reg_setting[packet_idx].reg_data = (uint32_t)((*ptr << 8) | *(ptr+1));
			i2c_reg_setting.reg_setting[packet_idx].delay = 0;
			i2c_reg_setting.reg_setting[packet_idx].data_mask = 0;
			CAM_DBG(CAM_OIS, "OIS_FW Reg:[0x%04x]: 0x%04x P:0x%x",
			    i2c_reg_setting.reg_setting[packet_idx].reg_addr,
			    i2c_reg_setting.reg_setting[packet_idx].reg_data,
			    (ptr-(uint8_t *)fw->data));
		}

		i2c_reg_setting.size = packet_idx;

		rc = dw9785_cci_write(&(o_ctrl->io_master_info), START_ADDR, 0x0000 + i);
		if (rc < 0) {
			CAM_ERR(CAM_OIS, "OIS FW i(%d) download failed. %d", i, rc);
			dw9785_deep_sleep(&(o_ctrl->io_master_info));
			goto release_firmware;
		}

		rc = camera_io_dev_write_continuous(&(o_ctrl->io_master_info), &i2c_reg_setting, CAM_SENSOR_I2C_WRITE_SEQ);
		if (rc < 0) {
			CAM_ERR(CAM_OIS, "OIS FW(prog) size(%d) i(%d) download failed. %d", total_bytes, i, rc);
			dw9785_deep_sleep(&(o_ctrl->io_master_info));
			goto release_firmware;
		}

		total_idx += (packet_idx*fw_type);
		CAM_DBG(CAM_OIS, "packet_idx: %d, total_idx: %d, i: %d", packet_idx, total_idx, i);
	}

	dw9785_delay_ms(300);

	dw9785_post_firmware_download(&(o_ctrl->io_master_info));

release_firmware:
	vfree(vaddr);
	vaddr = NULL;

	return rc;
}
