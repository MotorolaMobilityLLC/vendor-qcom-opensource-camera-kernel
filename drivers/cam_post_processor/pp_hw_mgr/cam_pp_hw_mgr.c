// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/of.h>
#include <linux/io.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/mutex.h>
#include <linux/spinlock_types.h>
#include <linux/workqueue.h>
#include <linux/timer.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/debugfs.h>
#include <media/cam_defs.h>
#include <media/cam_ope.h>
#include <media/cam_cpas.h>

#include "cam_sync_api.h"
#include "cam_packet_util.h"
#include "cam_hw.h"
#include "cam_hw_mgr_intf.h"
#include "cam_pp_hw_mgr.h"
#include "cam_smmu_api.h"
#include "cam_mem_mgr.h"
#include "cam_worker_wrapper_api.h"
#include "cam_debug_util.h"
#include "cam_soc_util.h"
#include "cam_trace.h"
#include "cam_cpas_api.h"
#include "cam_common_util.h"
#include "cam_cdm_intf_api.h"
#include "cam_cdm_util.h"
#include "cam_cdm.h"
#include "cam_compat.h"
#include "cam_mem_mgr_api.h"

static void __cam_pp_hw_mgr_timer_reset(
	struct cam_req_mgr_timer *watch_dog,
	uint32_t *watch_dog_reset_counter)
{
	if (watch_dog && watch_dog_reset_counter) {
		(*watch_dog_reset_counter)++;
		crm_timer_reset(watch_dog);
	}
}

static inline void __cam_pp_hw_mgr_find_active_ctx_hold_lock(
	struct cam_pp_hw_mgr *hw_mgr, struct cam_pp_hw_ctx_data **ctx_data)
{
	/*
	 * Lock held in this routine, unlock in caller.
	 * Lock held to ensure no ctx updates post finding a
	 * active ctx
	 */
	for (int i = 0; i < hw_mgr->max_contexts; i++) {
		if (!hw_mgr->ctx_data[i])
			continue;

		if (hw_mgr->ctx_data[i]->ctx_state !=
			CAM_PP_CTX_STATE_ACQUIRED)
			continue;

		mutex_lock(&hw_mgr->ctx_mutex[i]);
		*ctx_data = hw_mgr->ctx_data[i];
		return;
	}

	*ctx_data = NULL;
}

static int32_t __cam_pp_hw_mgr_irq_bh(void *priv, void *data)
{
	struct cam_pp_irq_bh_work_data *bh_work =
		(struct cam_pp_irq_bh_work_data *)data;
	struct cam_pp_hw_mgr *hw_mgr = priv;
	struct cam_pp_hw_ctx_data *ctx_data = NULL;
	struct cam_pp_hw_intf_data *dev_hw_intf = NULL;

	if (!bh_work || !hw_mgr)
		return -EINVAL;

	for (int i = 0; i < CAM_PP_HW_TYPE_MAX; i++) {
		if (hw_mgr->device_info[i].hw_dev_type != bh_work->th_payload.hw_type)
			continue;

		dev_hw_intf = hw_mgr->device_info[i].dev_intf[0];
		break;
	}

	if (likely(dev_hw_intf))
		dev_hw_intf->hw_intf->hw_ops.process_cmd(dev_hw_intf->hw_intf->hw_priv,
			CAM_PP_HW_PROCESS_IRQ_BH, (void *)&bh_work->th_payload,
			sizeof(struct cam_pp_irq_th_data));

	if (bh_work->th_payload.is_err) {
		__cam_pp_hw_mgr_find_active_ctx_hold_lock(hw_mgr, &ctx_data);

		/* Halt & reset cdm */
		if (likely(ctx_data))
			cam_cdm_handle_error(ctx_data->cdm_handle);

		/* Reset pp */
		if (likely(dev_hw_intf))
			dev_hw_intf->hw_intf->hw_ops.reset(
				dev_hw_intf->hw_intf->hw_priv, NULL, 0x0);

		/* Notify context */
		if (likely(ctx_data)) {
			struct cam_pp_hw_error_evt_data err_evt_data = {0};

			ctx_data->ctxt_event_cb(ctx_data->context_priv,
				CAM_PP_EVT_ID_ERROR, &err_evt_data);

			mutex_unlock(&hw_mgr->ctx_mutex[ctx_data->ctx_id]);
		}
	}
	return 0;
}

static inline void __cam_pp_hw_mgr_populate_irq_statuses(
	struct cam_pp_irq_th_data *dest, struct cam_pp_irq_th_data *src)
{
	dest->cpp_status = src->cpp_status;
	dest->top_status = src->top_status;
	dest->rd_status = src->rd_status;
	dest->wr_status = src->wr_status;
	dest->is_err = src->is_err;
}

static int __cam_pp_hw_mgr_irq_cb(void *priv, void *data)
{
	int rc = 0;
	unsigned long flags;
	struct cam_pp_hw_mgr *hw_mgr = (struct cam_pp_hw_mgr *)priv;
	struct cam_pp_irq_th_data *th_data = (struct cam_pp_irq_th_data *)data;
	struct cam_worker_wrapper_taskdata_args task;
	struct cam_pp_irq_bh_work_data *task_data;

	if (!hw_mgr || !th_data)
		return -EINVAL;

	spin_lock_irqsave(&hw_mgr->hw_mgr_lock, flags);
	rc = cam_worker_wrapper_get(hw_mgr->irq_bh_worker, &task);
	if (rc) {
		CAM_ERR(CAM_PP, "No empty task for bh handling on %s", hw_mgr->name);
		spin_unlock_irqrestore(&hw_mgr->hw_mgr_lock, flags);
		return rc;
	}

	task_data = (struct cam_pp_irq_bh_work_data *)cam_worker_wrapper_get_task_payload(
		hw_mgr->irq_bh_worker, &task);
	if (!task_data) {
		CAM_ERR(CAM_PP, "No task data for bh handling on %s", hw_mgr->name);
		spin_unlock_irqrestore(&hw_mgr->hw_mgr_lock, flags);
		cam_worker_wrapper_put(hw_mgr->irq_bh_worker, &task);
		rc = -EAGAIN;
		return rc;
	}

	__cam_pp_hw_mgr_populate_irq_statuses(&task_data->th_payload, th_data);
	task_data->type = CAM_PP_IRQ_BH_WORK_TYPE;
	task.task_priority = WORKER_TASK_PRIORITY_0;
	rc = cam_worker_wrapper_enqueue(hw_mgr->irq_bh_worker, &task,
		hw_mgr, task_data, __cam_pp_hw_mgr_irq_bh);
	if (rc)
		CAM_ERR(CAM_PP, "Failed to enqueue task for bh handling on %s",
		hw_mgr->name);

	spin_unlock_irqrestore(&hw_mgr->hw_mgr_lock, flags);
	return rc;
}

static int __cam_pp_hw_mgr_allocate_ctx(
	struct cam_pp_hw_mgr *hw_mgr)
{
	struct cam_pp_hw_ctx_data *ctx_data;
	int i;

	ctx_data = CAM_MEM_ZALLOC(sizeof(struct cam_pp_hw_ctx_data), GFP_KERNEL);
	if (!ctx_data) {
		CAM_ERR(CAM_PP,
			"Failed to allocate ctx data");
		return -ENOMEM;
	}

	for (i = 0; i < hw_mgr->max_contexts; i++) {
		if (!hw_mgr->ctx_data[i]) {
			hw_mgr->ctx_data[i] = ctx_data;
			ctx_data->ctx_id = i;
			break;
		}
	}

	if (i == hw_mgr->max_contexts) {
		CAM_ERR(CAM_PP,
			"Max contexts in use, failed to allocate a new one");
		CAM_MEM_FREE(ctx_data);
		return -ENOMEM;
	}

	return i;
}

static int __cam_pp_validate_acquire_device_type(
	struct cam_pp_hw_mgr *hw_mgr, uint32_t device_type)
{
	int rc = -EINVAL;

	switch (device_type) {
	case CAM_PP_CUSTOM_DEV_TYPE:
		if (hw_mgr->device_info[CAM_PP_HW_TYPE_DEFAULT].num_devices)
			return CAM_PP_HW_TYPE_DEFAULT;
		break;
	default:
		break;
	}

	return rc;
}

static int __cam_pp_get_ctx_acquire_info(
	struct cam_pp_hw_mgr *hw_mgr,
	struct cam_hw_acquire_args *args,
	struct cam_pp_acquire_dev_info *acquire_dev_info)
{
	enum cam_pp_hw_type hw_type;
	size_t total_expected_size;
	struct cam_pp_hw_device_info *device_info;

	if (args->num_acq > 1) {
		CAM_ERR(CAM_PP, "Invalid number of resources: %d",
			args->num_acq);
		return -EINVAL;
	}

	if (copy_from_user(acquire_dev_info,
		(void __user *)args->acquire_info,
		sizeof(struct cam_pp_acquire_dev_info))) {
		CAM_ERR(CAM_PP, "Failed in copying acquire args");
		return -EFAULT;
	}

	if (acquire_dev_info->stream_mode >= CAM_SECURE_MODE_SECURE) {
		CAM_ERR(CAM_PP, "Unsupported mode:%d", acquire_dev_info->stream_mode);
		return -EINVAL;
	}

	hw_type = __cam_pp_validate_acquire_device_type(hw_mgr, acquire_dev_info->device_type);
	if (hw_type < 0) {
		CAM_ERR(CAM_PP, "Invalid device type: %u requested", acquire_dev_info->device_type);
		return -EINVAL;
	}

	device_info =  &hw_mgr->device_info[hw_type];

	if ((acquire_dev_info->num_in_res > device_info->caps.num_in_ports) ||
		(acquire_dev_info->num_out_res > device_info->caps.num_out_ports)) {
		CAM_ERR(CAM_PP, "num_in: %u num_out: %u exceeding max supported: %u",
			acquire_dev_info->num_in_res, acquire_dev_info->num_out_res,
			CAM_PP_ACQ_RES_MAX);
		return -EINVAL;
	}

	if (acquire_dev_info->stream_type > CAM_PP_STREAM_TYPE_NRT) {
		CAM_ERR(CAM_PP, "Unsupported stream type: %u",
			acquire_dev_info->stream_type);
		return -EFAULT;
	}

	total_expected_size = (acquire_dev_info->num_in_res * sizeof(struct cam_pp_in_res_info)) +
		(acquire_dev_info->num_out_res * sizeof(struct cam_pp_out_res_info)) +
		sizeof(struct cam_pp_acquire_dev_info);
	if (acquire_dev_info->size < total_expected_size) {
		CAM_ERR(CAM_PP,
			"Invalid struct size: 0x%x expected total: 0x%x num_in: %u num_out: %u",
			acquire_dev_info->size, total_expected_size, acquire_dev_info->num_in_res,
			acquire_dev_info->num_out_res);
		return -EINVAL;
	}

	if (acquire_dev_info->num_in_res) {
		if ((acquire_dev_info->in_res_offset + (acquire_dev_info->num_in_res *
			sizeof(struct cam_pp_in_res_info))) > total_expected_size) {
			CAM_ERR(CAM_PP,
				"Invalid in_res offset: 0x%x expected total size: 0x%x num_in: %u ",
				acquire_dev_info->in_res_offset, total_expected_size,
				acquire_dev_info->num_in_res);
			return -EINVAL;
		}
	}

	if (acquire_dev_info->num_out_res) {
		if ((acquire_dev_info->out_res_offset + (acquire_dev_info->num_out_res *
			sizeof(struct cam_pp_out_res_info))) > total_expected_size) {
			CAM_ERR(CAM_PP,
				"Invalid out_res offset: 0x%x expected total size: 0x%x num_out: %u ",
				acquire_dev_info->out_res_offset, total_expected_size,
				acquire_dev_info->num_out_res);
			return -EINVAL;
		}
	}

	CAM_DBG(CAM_PP,
		"Stream Info -- Type: %u name: %s nrt_stripes_for_arb: %u stream_mode: %u batch_size: %u num_in: %u num_out: %u",
		acquire_dev_info->stream_type, acquire_dev_info->stream_name,
		acquire_dev_info->nrt_stripes_for_arb,
		acquire_dev_info->stream_mode, acquire_dev_info->batch_size,
		acquire_dev_info->num_in_res, acquire_dev_info->num_out_res);

	return 0;
}

static int __cam_pp_get_process_hw_stream_type(
	uint32_t device_type, uint32_t stream_type,
	int32_t *cdm_priority, uint64_t *frame_timeout)
{
	int hw_dev_type_internal = -1;

	if (device_type == CAM_PP_CUSTOM_DEV_TYPE) {
		hw_dev_type_internal = CAM_PP_HW_TYPE_DEFAULT;
		switch (stream_type) {
		case CAM_PP_STREAM_TYPE_RT:
			*cdm_priority = CAM_CDM_BL_FIFO_2;
			*frame_timeout = CAM_PP_REQ_RT_TIMEOUT;
			break;
		case CAM_PP_STREAM_TYPE_SRT:
			*cdm_priority = CAM_CDM_BL_FIFO_1;
			*frame_timeout = CAM_PP_REQ_SRT_TIMEOUT;
			break;
		case CAM_PP_STREAM_TYPE_NRT:
			*cdm_priority = CAM_CDM_BL_FIFO_0;
			*frame_timeout = CAM_PP_REQ_NRT_TIMEOUT;
			break;
		default:
			/* Stream Types already valided */
			break;
		}
	}

	return hw_dev_type_internal;
}

static int __cam_pp_hw_mgr_initialize_hw(
	struct cam_pp_hw_device_info *device_info)
{
	int rc;
	struct cam_hw_intf *pp_dev_intf;

	pp_dev_intf = device_info->dev_intf[0]->hw_intf;
	rc = pp_dev_intf->hw_ops.init(pp_dev_intf->hw_priv, NULL, 0x0);

	return rc;
}

static int __cam_pp_hw_mgr_set_irq_cb(
	bool set, struct cam_pp_hw_mgr *hw_mgr,
	struct cam_pp_hw_device_info *device_info)
{
	int rc;
	struct cam_pp_set_irq_cb_args irq_cb_args = {0};
	struct cam_hw_intf *pp_dev_intf;

	if (set) {
		irq_cb_args.priv = hw_mgr;
		irq_cb_args.hw_mgr_th = __cam_pp_hw_mgr_irq_cb;
	}

	pp_dev_intf = device_info->dev_intf[0]->hw_intf;
	rc = pp_dev_intf->hw_ops.process_cmd(pp_dev_intf->hw_priv,
		CAM_PP_HW_SET_IRQ_CB, &irq_cb_args, sizeof(irq_cb_args));

	return rc;
}

static int __cam_pp_hw_mgr_deinitialize_hw(
	struct cam_pp_hw_device_info *device_info)
{
	int rc;
	struct cam_hw_intf *pp_dev_intf;

	pp_dev_intf = device_info->dev_intf[0]->hw_intf;
	rc = pp_dev_intf->hw_ops.deinit(pp_dev_intf->hw_priv, NULL, 0x0);

	return rc;
}

static int __cam_pp_hw_mgr_acquire_hw(
	struct cam_pp_hw_ctx_data *ctx_data)
{
	int rc;
	struct cam_hw_intf *pp_dev_intf;

	/* Acquire from first HW core */
	pp_dev_intf = ctx_data->device_info->dev_intf[0]->hw_intf;
	rc = pp_dev_intf->hw_ops.process_cmd(
		pp_dev_intf->hw_priv, CAM_PP_HW_ACQUIRE_CMD,
		NULL, 0x0);

	return rc;
}

static int __cam_pp_hw_mgr_release_hw(
	struct cam_pp_hw_ctx_data *ctx_data)
{
	int rc;
	struct cam_hw_intf *pp_dev_intf;

	/* Release from first HW core */
	pp_dev_intf = ctx_data->device_info->dev_intf[0]->hw_intf;
	rc = pp_dev_intf->hw_ops.process_cmd(
		pp_dev_intf->hw_priv, CAM_PP_HW_RELEASE_CMD,
		NULL, 0x0);

	return rc;
}

static void __cam_pp_hw_mgr_clk_info_init(
	struct cam_pp_hw_ctx_data *ctx_data)
{
	struct cam_hw_info *dev;
	struct cam_hw_soc_info *soc_info;
	struct cam_pp_dev_clk_info *clk_info;

	dev = (struct cam_hw_info *)&ctx_data->device_info->dev_intf[0]->hw_intf->hw_priv;
	soc_info = &dev->soc_info;
	clk_info = &ctx_data->device_info->clk_info[0];
	clk_info->base_clk = soc_info->clk_rate[CAM_SVS_VOTE][soc_info->src_clk_idx];
	clk_info->curr_clk = soc_info->clk_rate[CAM_SVS_VOTE][soc_info->src_clk_idx];
	clk_info->threshold = CAM_PP_OVERCLK_THRESHOLD;
	clk_info->over_clked = 0;
	clk_info->uncompressed_bw = CAM_CPAS_DEFAULT_AXI_BW;
	clk_info->compressed_bw = CAM_CPAS_DEFAULT_AXI_BW;
	memset(clk_info->axi_path, 0,
		CAM_PP_MAX_PER_PATH_VOTES * sizeof(struct cam_cpas_axi_per_path_bw_vote));
	clk_info->watch_dog_reset_counter = 0;
}

static int __cam_pp_get_supported_clk_rates(
	struct cam_pp_hw_ctx_data *ctx_data)
{
	return 0;
}

static bool __cam_pp_hw_mgr_ctx_frame_pending(
	struct cam_pp_hw_ctx_data *ctx_data)
{
	return !bitmap_empty(ctx_data->bitmap, CAM_CTX_REQ_MAX);
}

static int __cam_pp_hw_mgr_ctx_remove_bw(
	struct cam_pp_hw_mgr *hw_mgr,
	struct cam_pp_hw_ctx_data *ctx_data)
{
	/* TO DO */


	return 0;
}

static void __cam_pp_hw_mgr_reset_dev_clk_info(
	struct cam_pp_hw_device_info *dev_info)
{
	struct cam_hw_info *dev;
	struct cam_hw_soc_info *soc_info;
	struct cam_pp_dev_clk_info *clk_info;

	dev = (struct cam_hw_info *)&dev_info->dev_intf[0]->hw_intf->hw_priv;
	soc_info = &dev->soc_info;
	clk_info = &dev_info->clk_info[0];

	clk_info->base_clk = 0;
	clk_info->curr_clk = soc_info->clk_rate[CAM_SVS_VOTE][soc_info->src_clk_idx];
	clk_info->threshold = CAM_PP_OVERCLK_THRESHOLD;
	clk_info->over_clked = 0;
	clk_info->uncompressed_bw = CAM_CPAS_DEFAULT_AXI_BW;
	clk_info->compressed_bw = CAM_CPAS_DEFAULT_AXI_BW;
}

static int32_t __cam_pp_ctx_req_timer_handler(void *priv, void *data)
{
	struct cam_pp_idle_monitor_work_data *task_data =
		(struct cam_pp_idle_monitor_work_data *)data;
	struct cam_pp_hw_mgr *hw_mgr = priv;
	struct cam_pp_hw_ctx_info *ctx_info =
		(struct cam_pp_hw_ctx_info *)task_data->data;
	struct cam_pp_hw_ctx_data *ctx_data;
	int rc = 0, ctx_id;

	if (!ctx_info) {
		CAM_ERR(CAM_PP, "ctx info is invalid");
		return -EINVAL;
	}

	ctx_id = ctx_info->ctx_id;
	ctx_data = ctx_info->ctx_data;
	if ((!ctx_data) || (ctx_id < 0) || (ctx_id >= hw_mgr->max_contexts)) {
		CAM_ERR(CAM_PP, "Invalid params ctx_data: %pK ctx_id: %d",
			ctx_data, ctx_id);
		return -EINVAL;
	}

	mutex_lock(&hw_mgr->ctx_mutex[ctx_id]);
	if (ctx_data != hw_mgr->ctx_data[ctx_id]) {
		CAM_WARN(CAM_PP,
			"ctx data is released before accessing it, ctx_id: %u",
			ctx_id);
		goto end;
	}

	if ((ctx_data->ctx_state != CAM_PP_CTX_STATE_ACQUIRED) ||
		(ctx_data->watch_dog_reset_counter == 0)) {
		CAM_DBG(CAM_PERF|CAM_PP, "%s: state %d, counter=%d",
			ctx_data->ctx_id_string, ctx_data->ctx_state,
			ctx_data->watch_dog_reset_counter);
		goto end;
	}

	if (__cam_pp_hw_mgr_ctx_frame_pending(ctx_data)) {
		__cam_pp_hw_mgr_timer_reset(ctx_data->watch_dog,
			&ctx_data->watch_dog_reset_counter);
		rc = -EBUSY;
		goto end;
	}

	__cam_pp_hw_mgr_ctx_remove_bw(hw_mgr, ctx_data);

end:
	mutex_unlock(&hw_mgr->ctx_mutex[ctx_id]);
	CAM_MEM_FREE(ctx_info);
	return rc;
}

static void __cam_pp_ctx_req_timer_cb(struct timer_list *timer_data)
{
	int rc;
	unsigned long flags;
	struct cam_worker_wrapper_taskdata_args task;
	struct cam_pp_idle_monitor_work_data *task_data;
	struct cam_req_mgr_timer *timer =
		container_of(timer_data, struct cam_req_mgr_timer, sys_timer);
	struct cam_pp_hw_ctx_data *ctx_data = timer->parent;
	struct cam_pp_hw_ctx_info *ctx_info;
	struct cam_pp_hw_mgr *hw_mgr = ctx_data->hw_mgr_priv;

	ctx_info = CAM_MEM_ZALLOC(sizeof(struct cam_pp_hw_ctx_info), GFP_ATOMIC);
	if (!ctx_info)
		return;

	ctx_info->ctx_data = ctx_data;
	ctx_info->ctx_id = ctx_data->ctx_id;

	spin_lock_irqsave(&hw_mgr->hw_mgr_lock, flags);
	rc = cam_worker_wrapper_get(hw_mgr->idle_monitor_worker, &task);
	if (rc) {
		CAM_ERR(CAM_PP, "%s: empty task", ctx_data->ctx_id_string);
		CAM_MEM_FREE(ctx_info);
		spin_unlock_irqrestore(&hw_mgr->hw_mgr_lock, flags);
		return;
	}

	task_data = (struct cam_pp_idle_monitor_work_data *)
		cam_worker_wrapper_get_task_payload(hw_mgr->idle_monitor_worker, &task);
	task_data->data = ctx_info;
	task_data->type = CAM_PP_TIMER_WORK_TYPE;
	task.task_priority = WORKER_TASK_PRIORITY_1;
	rc = cam_worker_wrapper_enqueue(hw_mgr->idle_monitor_worker, &task,
		hw_mgr, task_data, __cam_pp_ctx_req_timer_handler);
	if (rc) {
		CAM_ERR(CAM_PP, "Failed at enqueuing task to workq, ctx: %s",
			ctx_data->ctx_id_string);
		CAM_MEM_FREE(ctx_info);
	}
	spin_unlock_irqrestore(&hw_mgr->hw_mgr_lock, flags);
}

static int __cam_pp_hw_mgr_ctx_clk_info_init(
	struct cam_pp_hw_ctx_data *ctx_data)
{
	int i;

	ctx_data->ctx_clk_info.curr_fc = 0;
	ctx_data->ctx_clk_info.base_clk = 0;
	ctx_data->ctx_clk_info.uncompressed_bw = 0;
	ctx_data->ctx_clk_info.compressed_bw = 0;
	for (i = 0; i < CAM_PP_MAX_PER_PATH_VOTES; i++) {
		ctx_data->ctx_clk_info.axi_path[i].camnoc_bw = 0;
		ctx_data->ctx_clk_info.axi_path[i].mnoc_ab_bw = 0;
		ctx_data->ctx_clk_info.axi_path[i].mnoc_ib_bw = 0;
	}

	__cam_pp_get_supported_clk_rates(ctx_data);
	return 0;
}


static int32_t __cam_pp_hw_mgr_deinit_device_clk(
	void *priv, void *data)
{
	struct cam_pp_clk_update_cmd clk_upd_cmd = {0};
	struct cam_pp_hw_mgr *hw_mgr = (struct cam_pp_hw_mgr *)priv;
	struct cam_pp_idle_monitor_work_data *task_data =
		(struct cam_pp_idle_monitor_work_data *)data;
	struct cam_pp_hw_device_info *dev_info = task_data->data;
	struct cam_pp_dev_clk_info *dev_clk_info = &dev_info->clk_info[0];
	struct cam_pp_hw_ctx_data *ctx_data = NULL;
	struct cam_hw_intf *dev_intf;
	int rc = 0, i;
	bool busy = false;

	mutex_lock(&hw_mgr->hw_mgr_mutex);

	dev_clk_info->base_clk = 0;
	dev_clk_info->curr_clk = 0;
	dev_clk_info->over_clked = 0;

	for (i = 0; i < hw_mgr->max_contexts; i++) {
		mutex_lock(&hw_mgr->ctx_mutex[i]);
		if (!hw_mgr->ctx_data[i]) {
			mutex_unlock(&hw_mgr->ctx_mutex[i]);
			continue;
		}

		ctx_data = hw_mgr->ctx_data[i];
		if (ctx_data->ctx_state == CAM_PP_CTX_STATE_ACQUIRED) {
			if (ctx_data->device_info->hw_dev_type == dev_info->hw_dev_type) {
				busy = __cam_pp_hw_mgr_ctx_frame_pending(ctx_data);
				if (busy) {
					mutex_unlock(&hw_mgr->ctx_mutex[i]);
					break;
				}
				__cam_pp_hw_mgr_ctx_clk_info_init(ctx_data);
			}
		}
		mutex_unlock(&hw_mgr->ctx_mutex[i]);
	}

	if (busy) {
		__cam_pp_hw_mgr_timer_reset(dev_clk_info->watch_dog,
			&dev_clk_info->watch_dog_reset_counter);
		rc = -EBUSY;
		goto done;
	}

	if (i == hw_mgr->max_contexts) {
		CAM_ERR(CAM_PP, "No acquired ctx data found");
		rc = -EFAULT;
		goto done;
	}

	dev_intf = dev_info->dev_intf[0]->hw_intf;
	if (!dev_intf) {
		rc = -EINVAL;
		goto done;
	}

	clk_upd_cmd.clk_disable = true;
	dev_intf->hw_ops.process_cmd(dev_intf->hw_priv,
		CAM_PP_HW_CLK_CONTROL, &clk_upd_cmd, sizeof(clk_upd_cmd));

done:
	mutex_unlock(&hw_mgr->hw_mgr_mutex);
	return rc;
}

static void __cam_pp_hw_mgr_device_timer_cb(
	struct timer_list *timer_data)
{
	int rc;
	unsigned long flags;
	struct cam_worker_wrapper_taskdata_args task;
	struct cam_pp_idle_monitor_work_data *task_data;
	struct cam_req_mgr_timer *timer =
		container_of(timer_data, struct cam_req_mgr_timer, sys_timer);
	struct cam_pp_hw_device_info *dev_info = timer->parent;
	struct cam_pp_hw_mgr *hw_mgr = dev_info->clk_info[0].timeout_cb_data;

	spin_lock_irqsave(&hw_mgr->hw_mgr_lock, flags);
	rc = cam_worker_wrapper_get(hw_mgr->idle_monitor_worker, &task);
	if (rc) {
		CAM_ERR(CAM_PP, "Failed to get task for dev timer worker on %s", hw_mgr->name);
		spin_unlock_irqrestore(&hw_mgr->hw_mgr_lock, flags);
		return;
	}

	task_data = (struct cam_pp_idle_monitor_work_data *)
		cam_worker_wrapper_get_task_payload(hw_mgr->idle_monitor_worker, &task);
	task_data->data = timer->parent;
	task_data->type = CAM_PP_TIMER_WORK_TYPE;
	task.task_priority = WORKER_TASK_PRIORITY_1;
	rc = cam_worker_wrapper_enqueue(hw_mgr->idle_monitor_worker, &task,
		hw_mgr, task_data, __cam_pp_hw_mgr_deinit_device_clk);
	if (rc)
		CAM_ERR(CAM_PP, "Failed at enqueuing dev timer task on %s", hw_mgr->name);
	spin_unlock_irqrestore(&hw_mgr->hw_mgr_lock, flags);
}

static int __cam_pp_device_timer_start(
	void *hw_mgr_priv, struct cam_pp_hw_device_info *device_info)
{
	int rc = 0;
	struct cam_pp_dev_clk_info *dev_clk_info = NULL;

	dev_clk_info = &device_info->clk_info[0];
	if (!dev_clk_info->watch_dog) {
		dev_clk_info->timeout_cb_data = hw_mgr_priv;
		rc = crm_timer_init(&dev_clk_info->watch_dog,
			CAM_PP_DEV_IDLE_TIMEOUT, device_info,
			&__cam_pp_hw_mgr_device_timer_cb);
		if (rc)
			CAM_ERR(CAM_PP, "Failed to start device timer");
		dev_clk_info->watch_dog_reset_counter = 0;
	}
	return rc;
}

static void __cam_pp_device_timer_stop(
	struct cam_pp_hw_device_info *device_info)
{
	struct cam_pp_dev_clk_info *dev_clk_info =
		&device_info->clk_info[0];

	if (dev_clk_info->watch_dog) {
		dev_clk_info->watch_dog_reset_counter = 0;
		crm_timer_exit(&dev_clk_info->watch_dog);
		dev_clk_info->watch_dog = NULL;
	}
}

static int __cam_pp_ctx_req_timer_stop(
	struct cam_pp_hw_ctx_data *ctx_data)
{
	if (ctx_data->watch_dog) {
		CAM_DBG(CAM_PERF|CAM_PP, "%s: stop context request timer",
			ctx_data->ctx_id_string);
		ctx_data->watch_dog_reset_counter = 0;
		crm_timer_exit(&ctx_data->watch_dog);
		ctx_data->watch_dog = NULL;
	}
	return 0;
}

static int __cam_pp_ctx_req_timer_start(
	struct cam_pp_hw_ctx_data *ctx_data)
{
	int rc;

	rc = crm_timer_init(&ctx_data->watch_dog, ctx_data->frame_timeout,
		ctx_data, &__cam_pp_ctx_req_timer_cb);
	if (rc)
		CAM_ERR(CAM_PP, "%s: Failed to start timer", ctx_data->ctx_id_string);

	ctx_data->watch_dog_reset_counter = 0;

	CAM_DBG(CAM_PERF|CAM_PP, "%s: start timer", ctx_data->ctx_id_string);
	return rc;
}

static inline void __cam_pp_hw_mgr_put_ctx(
	struct cam_pp_hw_mgr *hw_mgr, uint32_t ctx_id)
{
	CAM_MEM_FREE(hw_mgr->ctx_data[ctx_id]->in_res);
	CAM_MEM_FREE(hw_mgr->ctx_data[ctx_id]->out_res);
	CAM_MEM_FREE(hw_mgr->ctx_data[ctx_id]);
	hw_mgr->ctx_data[ctx_id] = NULL;
}

static const char *__cam_pp_hw_dev_type_to_name(uint32_t dev_type)
{
	switch (dev_type) {
	case CAM_PP_STREAM_TYPE_RT:
		return "RT";
	case CAM_PP_STREAM_TYPE_SRT:
		return "SRT";
	case CAM_PP_STREAM_TYPE_NRT:
		return "NRT";
	default:
		return "Invalid";
	}
}

static bool __cam_pp_hw_mgr_validate_in_out_ports(
	uint32_t in_out_port_mask, uint32_t res_type)
{
	if (BIT((res_type & 0xFF)) & in_out_port_mask)
		return true;

	return false;
}

static int __cam_pp_hw_mgr_release_ctx_locked(
	struct cam_pp_hw_mgr *hw_mgr,
	struct cam_pp_hw_ctx_data *ctx_data)
{
	int rc;

	ctx_data->ctx_state = CAM_PP_CTX_STATE_RELEASE;
	rc = __cam_pp_hw_mgr_release_hw(ctx_data);
	if (rc)
		CAM_WARN(CAM_PP, "Release HW failed on ctx: %s",
			ctx_data->ctx_id_string);

	rc = cam_cdm_stream_off(ctx_data->cdm_handle);
	if (rc)
		CAM_WARN(CAM_PP, "CDM stream failed on ctx: %s",
			ctx_data->ctx_id_string);

	rc = cam_cdm_release(ctx_data->cdm_handle);
	if (rc)
		CAM_WARN(CAM_PP, "CDM release failed on ctx: %s",
			ctx_data->ctx_id_string);

	__cam_pp_hw_mgr_ctx_remove_bw(hw_mgr, ctx_data);
	__cam_pp_ctx_req_timer_stop(ctx_data);
	ctx_data->device_info->active_ctx_dev_count--;
	/* Remove stream's vote from total dev vote */
	ctx_data->device_info->clk_info[0].base_clk -=
		ctx_data->ctx_clk_info.base_clk;

	CAM_DBG(CAM_PP, "%s stream released",
		ctx_data->ctx_id_string);
	__cam_pp_hw_mgr_put_ctx(hw_mgr, ctx_data->ctx_id);

	return rc;
}

static int __cam_pp_hw_mgr_release(void *hw_mgr_priv,
	void *release_hw_args)
{
	int rc = 0, hw_dev_type, ctx_id;
	struct cam_hw_release_args *release_hw = release_hw_args;
	struct cam_pp_hw_mgr *hw_mgr = hw_mgr_priv;
	struct cam_pp_hw_ctx_data *ctx_data = NULL;

	if (!release_hw || !hw_mgr) {
		CAM_ERR(CAM_PP, "Invalid args: %pK %pK", release_hw, hw_mgr);
		return -EINVAL;
	}

	ctx_data = release_hw->ctxt_to_hw_map;
	if (!ctx_data) {
		CAM_ERR(CAM_ICP, "Invalid ctx data %pK", ctx_data);
		return -EINVAL;
	}

	ctx_id = ctx_data->ctx_id;
	mutex_lock(&hw_mgr->hw_mgr_mutex);
	mutex_lock(&hw_mgr->ctx_mutex[ctx_id]);
	if (ctx_data->ctx_state != CAM_PP_CTX_STATE_ACQUIRED) {
		CAM_WARN(CAM_PP,
			"%s: is not in acquired state, failed to release",
			ctx_data->ctx_id_string);
		mutex_unlock(&hw_mgr->ctx_mutex[ctx_id]);
		mutex_unlock(&hw_mgr->hw_mgr_mutex);
		return -EINVAL;
	}

	CAM_DBG(CAM_PP, "%s stream released", ctx_data->ctx_id_string);
	hw_dev_type	= ctx_data->device_info->hw_dev_type;
	__cam_pp_hw_mgr_release_ctx_locked(hw_mgr, ctx_data);
	mutex_unlock(&hw_mgr->ctx_mutex[ctx_id]);

	if (!hw_mgr->device_info[hw_dev_type].active_ctx_dev_count) {
		__cam_pp_hw_mgr_reset_dev_clk_info(
			&hw_mgr->device_info[hw_dev_type]);
		__cam_pp_hw_mgr_set_irq_cb(false, hw_mgr, &hw_mgr->device_info[hw_dev_type]);
		__cam_pp_hw_mgr_deinitialize_hw(&hw_mgr->device_info[hw_dev_type]);
		__cam_pp_device_timer_stop(&hw_mgr->device_info[hw_dev_type]);
	}
	mutex_unlock(&hw_mgr->hw_mgr_mutex);
	return rc;
}

static int __cam_pp_hw_mgr_populate_ctx_data(
	struct cam_hw_acquire_args *args,
	struct cam_pp_acquire_dev_info *acquire_dev_info,
	struct cam_pp_hw_ctx_data *ctx_data)
{
	/* user ptr not to be modified for correctness */
	const void __user *acquire_info = (const void __user *)args->acquire_info;
	const struct cam_pp_out_res_info __user *out_port;
	const struct cam_pp_in_res_info __user *in_port;
	uint32_t max_in_ports = ctx_data->device_info->caps.num_in_ports;
	uint32_t max_out_ports = ctx_data->device_info->caps.num_out_ports;
	bool valid_res;

	ctx_data->acq_inputs.nrt_stripes_arb =
		acquire_dev_info->nrt_stripes_for_arb;
	ctx_data->acq_inputs.stream_mode = acquire_dev_info->stream_mode;
	ctx_data->acq_inputs.feature_flag = acquire_dev_info->feature_flag;
	ctx_data->acq_inputs.batch_size = acquire_dev_info->batch_size;
	ctx_data->stream_type = acquire_dev_info->stream_type;

	if (acquire_dev_info->num_in_res) {
		ctx_data->in_res = CAM_MEM_ZALLOC_ARRAY(max_in_ports,
			sizeof(struct cam_pp_in_res_info), GFP_KERNEL);
		if (!ctx_data->in_res)
			return -ENOMEM;

		in_port = (const struct cam_pp_in_res_info __user *)
			(acquire_info + acquire_dev_info->in_res_offset);
		if (copy_from_user(&ctx_data->in_res[0], in_port,
			acquire_dev_info->num_in_res * sizeof(struct cam_pp_in_res_info))) {
			CAM_ERR(CAM_PP, "Failed in copying input port config");
			return -EFAULT;
		}

		ctx_data->num_in_res = acquire_dev_info->num_in_res;
		for (int i = 0; i < acquire_dev_info->num_in_res; i++) {
			valid_res = __cam_pp_hw_mgr_validate_in_out_ports(
				ctx_data->device_info->caps.in_port_mask,
				ctx_data->in_res[i].res_type);
			if (!valid_res) {
				CAM_ERR(CAM_PP, "Unsupported in res_type: %u ctx: %s",
					ctx_data->in_res[i].res_type, ctx_data->ctx_id_string);
				return -EINVAL;
			}

		CAM_DBG(CAM_PP,
			"IN res info -- res_type: %u format: %u width: %u height: %u pix_align: %u unpacker: %u max_stripe_size: %u fps: %u",
			ctx_data->in_res[i].res_type, ctx_data->in_res[i].format,
			ctx_data->in_res[i].width, ctx_data->in_res[i].height,
			ctx_data->in_res[i].pix_alignment, ctx_data->in_res[i].unpacker_format,
			ctx_data->in_res[i].max_stripe_size, ctx_data->in_res[i].fps);
		}
	}

	if (acquire_dev_info->num_out_res) {
		ctx_data->out_res = CAM_MEM_ZALLOC_ARRAY(max_out_ports,
			sizeof(struct cam_pp_out_res_info), GFP_KERNEL);
		if (!ctx_data->out_res)
			return -ENOMEM;

		out_port = (const struct cam_pp_out_res_info __user *)
			(acquire_info + acquire_dev_info->out_res_offset);
		if (copy_from_user(&ctx_data->out_res[0], out_port,
			acquire_dev_info->num_out_res * sizeof(struct cam_pp_out_res_info))) {
			CAM_ERR(CAM_PP, "Failed in copying output port config");
			return -EFAULT;
		}

		ctx_data->num_out_res = acquire_dev_info->num_out_res;
		for (int i = 0; i < acquire_dev_info->num_out_res; i++) {
			valid_res = __cam_pp_hw_mgr_validate_in_out_ports(
				ctx_data->device_info->caps.out_port_mask,
				ctx_data->out_res[i].res_type);
			if (!valid_res) {
				CAM_ERR(CAM_PP, "Unsupported out res_type: %u ctx: %s",
					ctx_data->out_res[i].res_type, ctx_data->ctx_id_string);
				return -EINVAL;
			}

		CAM_DBG(CAM_PP,
			"OUT res info -- res_type: %u format: %u width: %u height: %u pix_align: %u unpacker: %u pattern: %u period: %u",
			ctx_data->out_res[i].res_type, ctx_data->out_res[i].format,
			ctx_data->out_res[i].width, ctx_data->out_res[i].height,
			ctx_data->out_res[i].alignment, ctx_data->out_res[i].packer_format,
			ctx_data->out_res[i].subsample_pattern,
			ctx_data->out_res[i].subsample_period);
		}
	}

	CAM_DBG(CAM_PP,
		"%s nrt_stripes_arb: %u stream_mode: %u feature_flag: %u batch_size: %u",
		ctx_data->ctx_id_string, ctx_data->acq_inputs.nrt_stripes_arb,
		ctx_data->acq_inputs.stream_mode, ctx_data->acq_inputs.feature_flag,
		ctx_data->acq_inputs.batch_size);

	return 0;
}

static int __cam_pp_hw_mgr_acquire(void *hw_mgr_priv,
	void *acquire_hw_args)
{
	struct cam_hw_acquire_args *args = acquire_hw_args;
	struct cam_pp_hw_mgr *hw_mgr = hw_mgr_priv;
	struct cam_pp_acquire_dev_info acquire_dev_info = {0};
	int rc = 0, bitmap_size, ctx_id, cdm_priority;
	struct cam_pp_hw_ctx_data *ctx_data;
	struct cam_cdm_acquire_data cdm_acquire = {0};
	enum cam_pp_hw_type hw_dev_type;

	if ((!hw_mgr_priv) || (!acquire_hw_args)) {
		CAM_ERR(CAM_PP, "Invalid params: %pK %pK", hw_mgr_priv,
			acquire_hw_args);
		return -EINVAL;
	}

	mutex_lock(&hw_mgr->hw_mgr_mutex);
	ctx_id = __cam_pp_hw_mgr_allocate_ctx(hw_mgr);
	if (ctx_id < 0)
		goto end;

	rc = __cam_pp_get_ctx_acquire_info(hw_mgr, args, &acquire_dev_info);
	if (rc)
		goto free_ctx;

	mutex_lock(&hw_mgr->ctx_mutex[ctx_id]);
	ctx_data = hw_mgr->ctx_data[ctx_id];
	ctx_data->context_priv = args->context_data;
	ctx_data->hw_mgr_priv = hw_mgr_priv;
	ctx_data->ctxt_event_cb = args->event_cb;
	args->ctxt_to_hw_map = ctx_data;
	args->hw_mgr_ctx_id = ctx_data->ctx_id;

	hw_dev_type = __cam_pp_get_process_hw_stream_type(acquire_dev_info.device_type,
		acquire_dev_info.stream_type, &cdm_priority, &ctx_data->frame_timeout);
	if (hw_dev_type < 0) {
		CAM_ERR(CAM_PP, "Invalid device type picked for stream type: %u",
			acquire_dev_info.stream_type);
		rc = -EINVAL;
		goto get_dev_type_failed;
	}

	scnprintf(ctx_data->ctx_id_string, sizeof(ctx_data->ctx_id_string),
		"%s_%s_core_ctx[%d]_hwmgr_ctx[%d]",
		hw_mgr->name, __cam_pp_hw_dev_type_to_name(acquire_dev_info.stream_type),
		args->ctx_id, ctx_data->ctx_id);

	ctx_data->device_info = &hw_mgr->device_info[hw_dev_type];

	cdm_acquire.cell_index = 0;
	cdm_acquire.handle = 0;
	cdm_acquire.priority = cdm_priority;
	cdm_acquire.userdata = ctx_data;
	cdm_acquire.cam_cdm_callback = NULL;
	cdm_acquire.id = CAM_CDM_VIRTUAL;
	cdm_acquire.base_array_cnt = 1;
	cdm_acquire.base_array[0] =
		hw_mgr->device_info[hw_dev_type].cdm_reg_map[0];

	rc = cam_cdm_acquire(&cdm_acquire);
	if (rc) {
		CAM_ERR(CAM_PP, "Failed to acquire cdm for stream_type: %u priority: %d rc: %d",
			acquire_dev_info.stream_type, cdm_priority, rc);
		goto get_dev_type_failed;
	}

	ctx_data->cdm_handle = cdm_acquire.handle;
	ctx_data->cdm_ops = cdm_acquire.ops;

	rc = cam_cdm_stream_on(ctx_data->cdm_handle);
	if (rc) {
		CAM_ERR(CAM_PP, "Failed to streamon cdm for ctx: %s rc: %d",
			ctx_data->ctx_id_string, rc);
		goto cdm_streamon_failed;
	}

	bitmap_size = BITS_TO_LONGS(CAM_CTX_REQ_MAX) * sizeof(long);
	ctx_data->bitmap = CAM_MEM_ZALLOC(bitmap_size, GFP_KERNEL);
	if (!ctx_data->bitmap) {
		CAM_ERR(CAM_PP,
			"Failed to allocate stream bitmap for frame tracking", ctx_data->ctx_id);
			rc = -ENOMEM;
		goto bitmap_alloc_failed;
	}

	ctx_data->bits = bitmap_size * BITS_PER_BYTE;
	/* Save acquire params in ctx data */
	rc = __cam_pp_hw_mgr_populate_ctx_data(args, &acquire_dev_info, ctx_data);
	if (rc)
		goto acquire_populate_failed;

	rc = __cam_pp_hw_mgr_acquire_hw(ctx_data);
	if (rc)
		goto acquire_cmd_failed;

	if (!ctx_data->device_info->active_ctx_dev_count) {
		rc = __cam_pp_hw_mgr_initialize_hw(ctx_data->device_info);
		if (rc)
			goto hw_init_failed;

		rc = __cam_pp_hw_mgr_set_irq_cb(true, hw_mgr, ctx_data->device_info);
		if (rc) {
			__cam_pp_hw_mgr_deinitialize_hw(ctx_data->device_info);
			goto hw_init_failed;
		}

		__cam_pp_hw_mgr_clk_info_init(ctx_data);
	}

	__cam_pp_get_supported_clk_rates(ctx_data);
	__cam_pp_ctx_req_timer_start(ctx_data);
	__cam_pp_device_timer_start(hw_mgr, ctx_data->device_info);

	ctx_data->device_info->active_ctx_dev_count++;
	ctx_data->ctx_state = CAM_PP_CTX_STATE_ACQUIRED;

	CAM_DBG(CAM_PP, "%s acquired successfully", ctx_data->ctx_id_string);

	mutex_unlock(&hw_mgr->ctx_mutex[ctx_id]);
	mutex_unlock(&hw_mgr->hw_mgr_mutex);
	return 0;

hw_init_failed:
	__cam_pp_hw_mgr_release_hw(ctx_data);
acquire_populate_failed:
acquire_cmd_failed:
	CAM_MEM_FREE(ctx_data->bitmap);
bitmap_alloc_failed:
	cam_cdm_stream_off(ctx_data->cdm_handle);
cdm_streamon_failed:
	cam_cdm_release(ctx_data->cdm_handle);
get_dev_type_failed:
	mutex_unlock(&hw_mgr->ctx_mutex[ctx_id]);
free_ctx:
	__cam_pp_hw_mgr_put_ctx(hw_mgr, ctx_id);
end:
	mutex_unlock(&hw_mgr->hw_mgr_mutex);
	return rc;
}

static inline int __cam_pp_hw_mgr_translate_dev_type(
	enum cam_pp_hw_type hw_type)
{
	if (hw_type == CAM_PP_HW_TYPE_DEFAULT)
		return CAM_PP_CUSTOM_DEV_TYPE;

	return CAM_PP_UNKNOWN_DEV_TYPE;
}

static int __cam_pp_hw_mgr_handle_query_blob(void *user_data,
	uint32_t type, uint32_t size, uint8_t *data)
{
	int rc = 0;
	struct cam_pp_hw_mgr *hw_mgr;

	if (!user_data)
		return -EINVAL;

	hw_mgr = (struct cam_pp_hw_mgr *)user_data;

	switch (type) {
	case CAM_PP_GENERIC_QUERY_BLOB: {
		struct cam_pp_query_caps *query;

		if (size < sizeof(struct cam_pp_query_caps)) {
			CAM_ERR(CAM_PP,
				"Invalid size for query blob type: %d size: %u actual: %u",
				type, size, sizeof(struct cam_pp_query_caps));
			return -EINVAL;
		}

		query = (struct cam_pp_query_caps *)data;
		query->cdm_iommu_handle.non_secure = hw_mgr->pp_cdm_iommu_hdl.non_secure;
		query->cdm_iommu_handle.secure = hw_mgr->pp_cdm_iommu_hdl.secure;
		query->dev_iommu_handle.non_secure = hw_mgr->pp_iommu_hdl.non_secure;
		query->dev_iommu_handle.secure = hw_mgr->pp_iommu_hdl.secure;
		query->num_hws = hweight32(hw_mgr->hw_capability_mask);
		for (int i = 0, j = 0; i < CAM_PP_HW_TYPE_MAX; i++) {
			if (!hw_mgr->device_info[i].num_devices)
				continue;

			query->hw_info[j].hw_version = 0x0;
			query->hw_info[j].num_instances = hw_mgr->device_info[i].num_devices;
			query->hw_info[j].hw_dev_type = __cam_pp_hw_mgr_translate_dev_type(
				hw_mgr->device_info[i].hw_dev_type);
			j++;
		}
		CAM_DBG(CAM_PP, "Generic query blob processed");
	}
		break;
	default:
		CAM_WARN(CAM_PP, "Query blob type: %u not supported", type);
		rc = -EINVAL;
		break;
	}

	return rc;
}

static int __cam_pp_hw_mgr_get_hw_caps(
	void *hw_mgr_priv, void *query_blob_cmd)
{
	int rc;
	struct cam_pp_hw_mgr *hw_mgr = hw_mgr_priv;
	struct cam_query_caps_blob_cmd *query_blob;

	if (!hw_mgr || !query_blob_cmd)
		return -EINVAL;

	query_blob = (struct cam_query_caps_blob_cmd *)query_blob_cmd;

	rc = cam_packet_util_process_generic_blob(
		query_blob->blob_size, query_blob->query_blob,
		__cam_pp_hw_mgr_handle_query_blob, (void *)hw_mgr);

	return rc;
}

#ifdef CONFIG_CAM_TEST_IRQ_LINE
static int __cam_pp_hw_mgr_test_irq_line(struct cam_pp_hw_mgr *hw_mgr)
{
	int rc = 0, idx;
	uint32_t hw_cap_mask = hw_mgr->hw_capability_mask;
	struct cam_pp_hw_device_info *device_info;
	struct cam_hw_intf *pp_dev_intf;

	/* Iterate through all capability bits set in hw_cap_mask */
	while (hw_cap_mask) {
		/* Find first set bit (0-based index) */
		idx = ffs(hw_cap_mask) - 1;

		device_info = &hw_mgr->device_info[idx];
		for (int i = 0; i < device_info->num_devices; i++) {
			pp_dev_intf = device_info->dev_intf[i]->hw_intf;
			if (!pp_dev_intf)
				continue;

			rc = pp_dev_intf->hw_ops.test_irq_line(pp_dev_intf->hw_priv);
			if (rc) {
				CAM_ERR(CAM_PP,
					"Failed to verify IRQ line for dev_type: %d idx: %d",
					device_info->dev_type, idx);
				return rc;
			}
		}
		/* Clear the processed bit */
		hw_cap_mask &= (hw_cap_mask - 1);

	}
	CAM_INFO(CAM_PP, "Successfully verified IRQ lines");
	return rc;
}
#else
static int __cam_pp_hw_mgr_test_irq_line(struct cam_pp_hw_mgr *hw_mgr)
{
	CAM_ERR(CAM_PP, "IRQ line verification disabled");
	return -EPERM;
}
#endif

#if (defined(CONFIG_CAM_TEST_IRQ_LINE) && defined(CONFIG_CAM_TEST_IRQ_LINE_AT_PROBE))
static int __cam_pp_hw_mgr_test_irq_line_at_probe(struct cam_pp_hw_mgr *hw_mgr)
{
	return __cam_pp_hw_mgr_test_irq_line(hw_mgr);
}
#else
static int __cam_pp_hw_mgr_test_irq_line_at_probe(struct cam_pp_hw_mgr *hw_mgr)
{
	return 0;
}
#endif

static int __cam_pp_hw_mgr_set_irq_line_test(void *data, u64 val)
{
	__cam_pp_hw_mgr_test_irq_line(data);
	return 0;
}

static int __cam_pp_hw_mgr_get_irq_line_test(void *data, u64 *val)
{
	return 0;
}

DEFINE_SIMPLE_ATTRIBUTE(__cam_pp_hw_mgr_irq_line_test,
	__cam_pp_hw_mgr_get_irq_line_test,
	__cam_pp_hw_mgr_set_irq_line_test, "%08llu");

static int __cam_pp_hw_mgr_create_debugfs(
	struct cam_pp_hw_mgr *hw_mgr)
{
	int rc = 0;
	struct dentry *dbgfileptr = NULL;

	if (!cam_debugfs_available())
		return 0;

	rc = cam_debugfs_create_subdir("pp", &dbgfileptr);
	if (rc) {
		CAM_ERR(CAM_PP, "Could not create debugfs directory");
		rc = -ENOENT;
		goto end;
	}

	hw_mgr->dentry = dbgfileptr;
	debugfs_create_file("test_irq_line", 0644, hw_mgr->dentry,
		hw_mgr, &__cam_pp_hw_mgr_irq_line_test);

end:
	return rc;
}


static int __cam_pp_hw_mgr_create_worker_util(
	struct cam_pp_hw_mgr *hw_mgr, const char *worker_name,
	int num_tasks, int flags, void **work_ptr, void **worker_ptr)
{
	char q_name[32];
	struct cam_worker_wrapper_init_args args = {0};
	int rc;

	scnprintf(q_name, sizeof(q_name), "%s_%s", hw_mgr->name, worker_name);
	args.name = q_name;
	args.num_tasks = num_tasks;
	args.max_active = 0;
	args.in_irq = WORKER_USAGE_NON_IRQ;
	args.flag = flags;
	args.priv_data = NULL;
	args.index = 0;
	args.worker_ctx_priv = worker_ptr;

	rc = cam_worker_wrapper_init(&args, WORKER_CLASS_NRT);
	if (rc)
		return rc;

	*work_ptr = CAM_MEM_ZALLOC_ARRAY(num_tasks, sizeof(**work_ptr), GFP_KERNEL);
	if (!*work_ptr) {
		cam_worker_wrapper_deinit(*worker_ptr);
		return -ENOMEM;
	}

	for (int i = 0; i < num_tasks; i++)
		cam_worker_wrapper_payload_bind(*worker_ptr, *work_ptr, i);

	return 0;
}


static int __cam_pp_hw_mgr_create_workers(
	struct cam_pp_hw_mgr *hw_mgr)
{
	int rc;

	rc = __cam_pp_hw_mgr_create_worker_util(hw_mgr, "pp_request_worker",
		CAM_PP_WORKER_NUM_TASK_MAX, 0, (void **)&hw_mgr->request_work,
		&hw_mgr->request_worker);
	if (rc)
		return rc;

	rc = __cam_pp_hw_mgr_create_worker_util(hw_mgr, "pp_result_worker",
		CAM_PP_WORKER_NUM_TASK_MAX, 0, (void **)&hw_mgr->result_work,
		&hw_mgr->result_worker);
	if (rc)
		goto cleanup_request_worker;

	rc = __cam_pp_hw_mgr_create_worker_util(hw_mgr, "pp_idle_monitor_worker",
		CAM_PP_WORKER_NUM_TASK_MIN, 0, (void **)&hw_mgr->idle_monitor_work,
		&hw_mgr->idle_monitor_worker);
	if (rc)
		goto cleanup_result_worker;

	rc = __cam_pp_hw_mgr_create_worker_util(hw_mgr, "pp_irq_bh_worker",
		CAM_PP_WORKER_NUM_TASK_MAX, (CAM_WORKER_FLAG_HIGHPRI | CAM_WORKER_FLAG_SERIAL),
		(void **)&hw_mgr->irq_bh_work, &hw_mgr->irq_bh_worker);
	if (rc)
		goto cleanup_idle_worker;

	return 0;

cleanup_idle_worker:
	CAM_MEM_FREE(hw_mgr->idle_monitor_work);
	cam_worker_wrapper_deinit(hw_mgr->idle_monitor_worker);
cleanup_result_worker:
	CAM_MEM_FREE(hw_mgr->result_work);
	cam_worker_wrapper_deinit(hw_mgr->result_worker);
cleanup_request_worker:
	CAM_MEM_FREE(hw_mgr->request_work);
	cam_worker_wrapper_deinit(hw_mgr->request_worker);

	return rc;
}

static inline void __cam_pp_hw_mgr_destroy_workers(
	struct cam_pp_hw_mgr *hw_mgr)
{
	cam_worker_wrapper_deinit(hw_mgr->result_worker);
	cam_worker_wrapper_deinit(hw_mgr->request_worker);
	cam_worker_wrapper_deinit(hw_mgr->idle_monitor_worker);
	cam_worker_wrapper_deinit(hw_mgr->irq_bh_worker);

	CAM_MEM_FREE(hw_mgr->request_work);
	CAM_MEM_FREE(hw_mgr->result_work);
	CAM_MEM_FREE(hw_mgr->idle_monitor_work);
	CAM_MEM_FREE(hw_mgr->irq_bh_work);
}

static void __cam_pp_hw_mgr_deinitialize_devices(
	struct cam_pp_hw_mgr *hw_mgr)
{
	int32_t idx;

	while (hw_mgr->hw_capability_mask) {
		idx = ffs(hw_mgr->hw_capability_mask) - 1;

		CAM_MEM_FREE(hw_mgr->device_info[idx].cdm_reg_map);
		CAM_MEM_FREE(hw_mgr->device_info[idx].clk_info);
		CAM_MEM_FREE(hw_mgr->device_info[idx].dev_intf);
		hw_mgr->hw_capability_mask &= (hw_mgr->hw_capability_mask - 1);
	}
}

static int __cam_pp_hw_mgr_initialize_devices(struct device_node *np,
	struct cam_pp_hw_mgr *hw_mgr)
{
	int rc = 0, i, dev_type;
	uint32_t num;
	struct cam_hw_info *pp_device;
	struct cam_hw_soc_info *soc_info;
	struct cam_hw_intf *pp_dev_intf;

	rc = of_property_read_u32(np, "num-cpp", &num);
	if (!rc) {
		dev_type = CAM_PP_HW_TYPE_DEFAULT;
		hw_mgr->hw_capability_mask |= BIT(dev_type);
		hw_mgr->device_info[dev_type].num_devices = num;
		hw_mgr->device_info[dev_type].hw_dev_type = dev_type;
		hw_mgr->device_info[dev_type].dev_intf =
			CAM_MEM_ZALLOC_ARRAY(num, sizeof(struct cam_pp_hw_intf_data *),
			GFP_KERNEL);
		if (!hw_mgr->device_info[dev_type].dev_intf)
			return -ENOMEM;

		hw_mgr->device_info[dev_type].clk_info =
			CAM_MEM_ZALLOC_ARRAY(num, sizeof(struct cam_pp_dev_clk_info), GFP_KERNEL);
		if (!hw_mgr->device_info[dev_type].clk_info) {
			rc = -ENOMEM;
			goto cleanup_dev_intf;
		}

		hw_mgr->device_info[dev_type].cdm_reg_map =
			CAM_MEM_ZALLOC_ARRAY(num, sizeof(struct cam_soc_reg_map *), GFP_KERNEL);
		if (!hw_mgr->device_info[dev_type].cdm_reg_map) {
			rc = -ENOMEM;
			goto cleanup_clk_info;
		}

		for (i = 0; i < num; i++) {
			rc = cam_cpp_hw_init(&hw_mgr->device_info[dev_type].dev_intf[i], i);
			if (rc)
				goto cleanup_pp_default;

			pp_dev_intf = hw_mgr->device_info[dev_type].dev_intf[i]->hw_intf;
			pp_device = pp_dev_intf->hw_priv;
			soc_info = &pp_device->soc_info;
			hw_mgr->device_info[dev_type].cdm_reg_map[i] =
				soc_info->reg_map[0].mem_base;
			/* Query once per device */
			if (i == 0) {
				pp_dev_intf->hw_ops.process_cmd(pp_dev_intf->hw_priv,
					CAM_PP_HW_QUERY_CAPS, &hw_mgr->device_info[dev_type].caps,
					sizeof(struct cam_pp_hw_capability));
			}
		}
	}

	if (unlikely(!hw_mgr->hw_capability_mask)) {
		CAM_ERR(CAM_PP, "No post processor HWs found for %s", hw_mgr->name);
		rc = -EINVAL;
	}

	return rc;

cleanup_pp_default:
	CAM_MEM_FREE(hw_mgr->device_info[dev_type].cdm_reg_map);
cleanup_clk_info:
	CAM_MEM_FREE(hw_mgr->device_info[dev_type].clk_info);
cleanup_dev_intf:
	CAM_MEM_FREE(hw_mgr->device_info[dev_type].dev_intf);
	return rc;
}

int cam_pp_hw_mgr_init(char *dev_name, uint32_t max_contexts,
	enum cam_pp_subdev_type dev_type, struct device_node *of_node,
	struct cam_hw_mgr_intf *hw_mgr_intf, void **pp_hw_mgr, int *iommu_hdl)
{
	int i, rc = 0;
	struct cam_pp_hw_mgr *hw_mgr = NULL;

	if (!of_node || !hw_mgr_intf || !pp_hw_mgr || !iommu_hdl) {
		CAM_ERR(CAM_PP,
			"Invalid args of_node %pK hw_mgr_intf %pK hw_mgr %pK iommu_hdl %pK",
			of_node, hw_mgr_intf, pp_hw_mgr, iommu_hdl);
		return -EINVAL;
	}

	memset(hw_mgr_intf, 0, sizeof(struct cam_hw_mgr_intf));

	hw_mgr = CAM_MEM_ZALLOC(sizeof(struct cam_pp_hw_mgr), GFP_KERNEL);
	if (!hw_mgr) {
		CAM_ERR(CAM_PP, "Failed to allocate hw_mgr for driver: %s",
			dev_name);
		return -ENOMEM;
	}

	hw_mgr->max_contexts = max_contexts;
	hw_mgr->name = dev_name;
	hw_mgr->hw_mgr_type = dev_type;
	mutex_init(&hw_mgr->hw_mgr_mutex);

	rc = __cam_pp_hw_mgr_initialize_devices(of_node, hw_mgr);
	if (rc) {
		CAM_ERR(CAM_PP, "Failed to initialize devices for driver: %s", dev_name);
		goto free_hw_mgr;
	}

	hw_mgr->ctx_data = CAM_MEM_ZALLOC_ARRAY(max_contexts,
		sizeof(struct cam_pp_hw_ctx_data), GFP_KERNEL);
	if (!hw_mgr->ctx_data) {
		CAM_ERR(CAM_PP,
			"Failed at allocating context [max: %d] data memory for driver: %s",
			max_contexts, dev_name);
		rc = -ENOMEM;
		goto free_devices;
	}

	hw_mgr->ctx_mutex = CAM_MEM_ZALLOC_ARRAY(max_contexts,
		sizeof(struct mutex), GFP_KERNEL);
	if (!hw_mgr->ctx_mutex) {
		CAM_ERR(CAM_PP,
			"Failed at allocating memmory for ctx [max: %d] mutex for driver: %s",
			max_contexts, dev_name);
		rc = -ENOMEM;
		goto free_ctx_data;
	}

	for (i = 0; i < max_contexts; i++)
		mutex_init(&hw_mgr->ctx_mutex[i]);

	hw_mgr_intf->hw_mgr_priv = hw_mgr;
	hw_mgr_intf->hw_caps_blob_query = __cam_pp_hw_mgr_get_hw_caps;
	hw_mgr_intf->hw_acquire = __cam_pp_hw_mgr_acquire;
	hw_mgr_intf->hw_release = __cam_pp_hw_mgr_release;

	rc = cam_smmu_get_handle(dev_name, &hw_mgr->pp_iommu_hdl.non_secure);
	if (rc) {
		CAM_ERR(CAM_PP, "mmu handle for %s failed: %d", dev_name, rc);
		goto free_ctx_mutex;
	}

	rc = cam_smmu_get_handle("cam-secure", &hw_mgr->pp_iommu_hdl.secure);
	if (rc) {
		CAM_ERR(CAM_PP, "Getting secure mmu handle failed rc: %d for driver: %s",
			rc, dev_name);
		goto free_iommu_hdl;
	}

	rc = cam_cdm_get_iommu_handle(dev_name, &hw_mgr->pp_cdm_iommu_hdl);
	if (rc) {
		CAM_ERR(CAM_PP, "get cdm mmu handle for %s failed rc: %d",
			dev_name, rc);
		goto free_pp_secure_hdl;
	}

	rc = __cam_pp_hw_mgr_create_workers(hw_mgr);
	if (rc) {
		CAM_ERR(CAM_PP, "Failed to create workers rc: %d for driver: %s",
			rc, dev_name);
		goto free_cdm_iommu_hdl;
	}

	*pp_hw_mgr = hw_mgr;
	*iommu_hdl = hw_mgr->pp_iommu_hdl.non_secure;
	spin_lock_init(&hw_mgr->hw_mgr_lock);
	if (__cam_pp_hw_mgr_create_debugfs(hw_mgr))
		CAM_WARN(CAM_PP, "Failed to create debugfs for %s", hw_mgr->name);

	if (__cam_pp_hw_mgr_test_irq_line_at_probe(hw_mgr))
		CAM_WARN(CAM_PP, "IRQ line test failed for %s", hw_mgr->name);

	CAM_DBG(CAM_PP, "%s successfully initialized", hw_mgr->name);
	return 0;

free_cdm_iommu_hdl:
	cam_smmu_destroy_handle(hw_mgr->pp_cdm_iommu_hdl.non_secure);
free_pp_secure_hdl:
	cam_smmu_destroy_handle(hw_mgr->pp_iommu_hdl.secure);
free_iommu_hdl:
	cam_smmu_destroy_handle(hw_mgr->pp_iommu_hdl.non_secure);
free_ctx_mutex:
	for (i = 0; i < hw_mgr->max_contexts; i++)
		mutex_destroy(&hw_mgr->ctx_mutex[i]);
	CAM_MEM_FREE(hw_mgr->ctx_mutex);
free_ctx_data:
	CAM_MEM_FREE(hw_mgr->ctx_data);
free_devices:
	__cam_pp_hw_mgr_deinitialize_devices(hw_mgr);
free_hw_mgr:
	CAM_MEM_FREE(hw_mgr);

	return rc;
}

void cam_pp_hw_mgr_deinit(void *pp_hw_mgr)
{
	int i, j;
	struct cam_pp_hw_mgr *hw_mgr = (struct cam_pp_hw_mgr *)pp_hw_mgr;

	hw_mgr->dentry = NULL;

	__cam_pp_hw_mgr_destroy_workers(pp_hw_mgr);

	cam_smmu_destroy_handle(hw_mgr->pp_cdm_iommu_hdl.non_secure);
	cam_smmu_destroy_handle(hw_mgr->pp_iommu_hdl.non_secure);

	for (i = 0; i < CAM_PP_HW_TYPE_MAX; i++) {
		if (!hw_mgr->device_info[i].num_devices)
			continue;

		for (j = 0; j < hw_mgr->device_info[i].num_devices; j++)
			CAM_MEM_FREE(hw_mgr->device_info[i].dev_intf[j]);

		memset(&hw_mgr->device_info[i], 0x0,
			sizeof(struct cam_pp_hw_device_info));
	}

	for (i = 0; i < hw_mgr->max_contexts; i++) {
		mutex_destroy(&hw_mgr->ctx_mutex[i]);
		if (!hw_mgr->ctx_data[i])
			continue;

		CAM_MEM_FREE(hw_mgr->ctx_data[i]);
	}
	__cam_pp_hw_mgr_deinitialize_devices(hw_mgr);
	mutex_destroy(&hw_mgr->hw_mgr_mutex);
	CAM_MEM_FREE(hw_mgr->ctx_mutex);
	CAM_MEM_FREE(hw_mgr->ctx_data);
	CAM_MEM_FREE(hw_mgr);
}
