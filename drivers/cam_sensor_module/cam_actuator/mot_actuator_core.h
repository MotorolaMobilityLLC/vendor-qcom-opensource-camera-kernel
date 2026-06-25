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
#ifndef __MOT_ACTUATOR_CORE_H__
#define __MOT_ACTUATOR_CORE_H__

#include <linux/ioctl.h>
#include <linux/videodev2.h>

#define MOT_ACTUATOR_NAME "mot_actuator"

#define MOT_ACTUATOR_READ \
	_IOWR('X', BASE_VIDIOC_PRIVATE + 50, int)
#define MOT_ACTUATOR_READ32 \
	_IOWR('X', BASE_VIDIOC_PRIVATE + 50, int)

#define MOT_ACTUATOR_WRITE \
	_IOWR('X', BASE_VIDIOC_PRIVATE + 51, int)
#define MOT_ACTUATOR_WRITE32 \
	_IOWR('X', BASE_VIDIOC_PRIVATE + 51, int)

#define MOT_ACTUATOR_INIT \
	_IOWR('X', BASE_VIDIOC_PRIVATE + 52, int)
#define MOT_ACTUATOR_INIT32 \
	_IOWR('X', BASE_VIDIOC_PRIVATE + 52, int)

#define MOT_ACTUATOR_RELEASE \
	_IOWR('X', BASE_VIDIOC_PRIVATE + 53, int)
#define MOT_ACTUATOR_RELEASE32 \
	_IOWR('X', BASE_VIDIOC_PRIVATE + 53, int)

#define MOT_ACTUATOR_EXIT \
	_IOWR('X', BASE_VIDIOC_PRIVATE + 54, int)
#define MOT_ACTUATOR_EXIT32 \
	_IOWR('X', BASE_VIDIOC_PRIVATE + 54, int)

void mot_actuator_handle_exile(void);
int mot_actuator_driver_init(void);
void mot_actuator_driver_exit(void);

int mot_actuator_on_vibrate_start(void);
int mot_actuator_on_vibrate_stop(void);
int mot_actuator_get_workqueue_status(void);

#endif /*__MOT_ACTUATOR_CORE_H__*/
