// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 */

#include <linux/string.h>
#include "cam_common_wr_bus.h"
#include "cam_debug_util.h"
#include "cam_cdm_util.h"
#include "cam_mem_mgr_api.h"
#include "cam_io_util.h"
#include "cam_wr_bus_common_query_v1.h"

#define MAX_REG_VAL_PAIR_SIZE 64

/* Add reg/val pair to buffer array and update the index */
#define CAM_WR_BUS_ADD_REG_VAL_PAIR(buf_array, length, index, offset, val)     \
	do {                                                                       \
		if (unlikely((index + 2) >= length)) {                                 \
			CAM_ERR(CAM_UTIL,                                                  \
				"Exceed buf size %u when adding reg/val at index %u and %u",   \
				length, index, (index + 1));                                   \
		} else {                                                               \
			buf_array[(index)++] = offset;                                     \
			buf_array[(index)++] = val;                                        \
		}                                                                      \
	} while (0)

struct cam_common_wr_bus_context {
	struct list_head               list;
	struct cam_common_wr_bus      *bus_hdl;
	uint64_t                       resource_acquired_mask;
	uint32_t                       ctx_id;
	struct list_head               res_list;
	uint32_t                       acquired_hw_ctx[CAM_COMMON_BUS_OUT_MAX];
};

struct cam_common_wr_bus_reg_val_info {
	uint32_t     is_valid;
	uint32_t     num_val;
	uint32_t     reg_val_pair[MAX_REG_VAL_PAIR_SIZE];
};

struct cam_common_wr_bus_stripe_info {
	uint32_t                               num_stripes;
	struct cam_common_wr_bus_reg_val_info *stripe_info[CAM_COMMON_BUS_MAX_STRIPES];
};

struct cam_common_bus_pass_cfg {
	struct list_head                      list;
	uint32_t                              context_pass_id;
	uint32_t                              num_planes;
	uint32_t                              stride;
	uint32_t                              height;
	struct cam_common_wr_bus_reg_val_info sys_cache_info;
	struct cam_common_wr_bus_reg_val_info stream_cfg;
	struct cam_common_wr_bus_stripe_info  stripe_cfg;
	struct cam_common_wr_bus_reg_val_info ubwc_cfg;
};

struct cam_common_wr_bus_res {
	struct list_head               list;
	uint32_t                       csl_res;
	uint32_t                       valid_passes;
	uint32_t                       valid_ctx;
	struct list_head               pass_list;
};

enum cam_common_bus_packer_format {
	CAM_COMMON_BUS_PACKER_FMT_PLAIN_128,
	CAM_COMMON_BUS_PACKER_FMT_PLAIN_8,
	CAM_COMMON_BUS_PACKER_FMT_PLAIN_8_ODD_EVEN,
	CAM_COMMON_BUS_PACKER_FMT_PLAIN_8_LSB_MSB_10,
	CAM_COMMON_BUS_PACKER_FMT_PLAIN_8_LSB_MSB_10_ODD_EVEN,
	CAM_COMMON_BUS_PACKER_FMT_PLAIN_16_10BPP,
	CAM_COMMON_BUS_PACKER_FMT_PLAIN_16_12BPP,
	CAM_COMMON_BUS_PACKER_FMT_PLAIN_16_14BPP,
	CAM_COMMON_BUS_PACKER_FMT_PLAIN_16_16BPP,
	CAM_COMMON_BUS_PACKER_FMT_PLAIN_32,
	CAM_COMMON_BUS_PACKER_FMT_PLAIN_64,
	CAM_COMMON_BUS_PACKER_FMT_TP_10,
	CAM_COMMON_BUS_PACKER_FMT_MIPI10,
	CAM_COMMON_BUS_PACKER_FMT_MIPI12,
	CAM_COMMON_BUS_PACKER_FMT_MIPI14,
	CAM_COMMON_BUS_PACKER_FMT_MIPI20,
	CAM_COMMON_BUS_PACKER_FMT_PLAIN_32_20BPP,
	CAM_COMMON_BUS_PACKER_FMT_PLAIN24,
	CAM_COMMON_BUS_PACKER_FMT_PLAIN48
};

static inline void cam_common_wr_bus_try_dump_pairs(
	uint32_t **dump_addr, size_t *remaining_dump_size,
	const uint32_t *pairs, size_t num_dwords,
	uint64_t log_type, int ctx_id)
{
	int rc;

	/* Dump is optional: if any pointer/space missing, it's a no-op */
	if (!pairs || !dump_addr || !remaining_dump_size)
		return;

	if (!*dump_addr || !*remaining_dump_size)
		return;

	rc = cam_common_dump_reg_pairs_to_buf(pairs, num_dwords,
		dump_addr, remaining_dump_size);
	if (rc)
		CAM_ERR(log_type, "ctx: %d dump failed rc: %d", ctx_id, rc);
}

int cam_common_bus_wr_init_hw(uint32_t *bus_hdl)
{
	int rc = 0;
	struct cam_common_wr_bus *wr_bus = NULL;
	struct cam_common_wr_bus_hw_info *hw_info = NULL;

	if (!bus_hdl) {
		CAM_ERR(CAM_UTIL, "Invalid bus handle: NULL pointer");
		return -EINVAL;
	}

	wr_bus = (struct cam_common_wr_bus *)bus_hdl;
	hw_info = wr_bus->hw_info;

	CAM_DBG(hw_info->log_type, "%s[%d]: Initializing write bus HW",
		hw_info->hw_type, wr_bus->hw_idx);

	CAM_DBG(hw_info->log_type, "%s[%d]: Write IRQ mask0: 0x%x",
		hw_info->hw_type, wr_bus->hw_idx, hw_info->irq_mask[0]);
	cam_io_w(hw_info->irq_mask[0],
		wr_bus->hw_base + hw_info->wr_bus_base + hw_info->common_reg->irq_mask0);

	CAM_DBG(hw_info->log_type, "%s[%d]: Write IRQ mask1: 0x%x",
		hw_info->hw_type, wr_bus->hw_idx, hw_info->irq_mask[1]);
	cam_io_w(hw_info->irq_mask[1],
		wr_bus->hw_base + hw_info->wr_bus_base + hw_info->common_reg->irq_mask1);

	CAM_DBG(hw_info->log_type, "%s[%d]: Write IRQ mask2: 0x%x",
		hw_info->hw_type, wr_bus->hw_idx, hw_info->irq_mask[2]);
	cam_io_w(hw_info->irq_mask[2],
		wr_bus->hw_base + hw_info->wr_bus_base + hw_info->common_reg->irq_mask2);

	CAM_DBG(hw_info->log_type, "%s[%d]: Write UBWC static ctrl: 0x%x",
		hw_info->hw_type, wr_bus->hw_idx, hw_info->ubwc_static_ctrl);
	cam_io_w(hw_info->ubwc_static_ctrl,
		wr_bus->hw_base + hw_info->wr_bus_base + hw_info->common_reg->ubwc_static_ctrl);

	CAM_DBG(hw_info->log_type, "%s[%d]: Write bus HW initialization complete",
		hw_info->hw_type, wr_bus->hw_idx);
	return rc;
}

int cam_common_bus_wr_deinit_hw(uint32_t *bus_hdl)
{
	int rc = 0;
	struct cam_common_wr_bus *wr_bus = NULL;
	struct cam_common_wr_bus_hw_info *hw_info = NULL;

	if (!bus_hdl) {
		CAM_ERR(CAM_UTIL, "Invalid argument: bus_hdl is NULL");
		return -EINVAL;
	}

	wr_bus = (struct cam_common_wr_bus *)bus_hdl;
	hw_info = wr_bus->hw_info;

	cam_io_w(0, wr_bus->hw_base + hw_info->wr_bus_base + hw_info->common_reg->irq_mask0);
	cam_io_w(0, wr_bus->hw_base + hw_info->wr_bus_base + hw_info->common_reg->irq_mask1);
	cam_io_w(0, wr_bus->hw_base + hw_info->wr_bus_base + hw_info->common_reg->irq_mask2);

	CAM_DBG(hw_info->log_type, "%s[%d]: Write bus HW deinitialized",
		hw_info->hw_type, wr_bus->hw_idx);

	return rc;
}

static int cam_common_bus_wr_top_half(uint32_t *bus_hdl, void **th_payload)
{
	unsigned long flags;
	uint32_t irq_status0 = 0, irq_status1 = 0, irq_status2 = 0;
	struct cam_common_wr_bus *wr_bus = NULL;
	struct cam_common_wr_bus_hw_info *hw_info = NULL;
	struct cam_common_wr_bus_th_payload *evnt_param = NULL;

	if (unlikely(!bus_hdl || !th_payload)) {
		CAM_ERR(CAM_UTIL,
			"Invalid arguments: bus_hdl=%pK, th_payload=%pK",
			bus_hdl, th_payload);
		return -EINVAL;
	}

	wr_bus = (struct cam_common_wr_bus *)bus_hdl;
	hw_info = wr_bus->hw_info;
	if (unlikely(!hw_info || !hw_info->common_reg)) {
		CAM_ERR(CAM_UTIL, "Missing HW info or register map");
		return -EINVAL;
	}

	if (hw_info->common_reg->irq_status0)
		irq_status0 = cam_io_r(wr_bus->hw_base +
			hw_info->wr_bus_base + hw_info->common_reg->irq_status0);
	if (hw_info->common_reg->irq_status1)
		irq_status1 = cam_io_r(wr_bus->hw_base +
			hw_info->wr_bus_base + hw_info->common_reg->irq_status1);
	if (hw_info->common_reg->irq_status2)
		irq_status2 = cam_io_r(wr_bus->hw_base +
			hw_info->wr_bus_base + hw_info->common_reg->irq_status2);

	/* No relevant bits to process */
	if (!((irq_status0 & hw_info->irq_mask[0]) ||
		(irq_status1 & hw_info->irq_mask[1]) ||
		(irq_status2 & hw_info->irq_mask[2])))
		return -EAGAIN;

	if (hw_info->common_reg->irq_clr0)
		cam_io_w(irq_status0,
			wr_bus->hw_base + hw_info->wr_bus_base + hw_info->common_reg->irq_clr0);
	if (hw_info->common_reg->irq_clr1)
		cam_io_w(irq_status1,
			wr_bus->hw_base + hw_info->wr_bus_base + hw_info->common_reg->irq_clr1);
	if (hw_info->common_reg->irq_clr2)
		cam_io_w(irq_status2,
			wr_bus->hw_base + hw_info->wr_bus_base + hw_info->common_reg->irq_clr2);

	cam_io_w(1, wr_bus->hw_base + hw_info->wr_bus_base + hw_info->common_reg->irq_cmd);

	spin_lock_irqsave(&wr_bus->payload_lock, flags);
	if (list_empty(&wr_bus->payload_list)) {
		*th_payload = NULL;
		spin_unlock_irqrestore(&wr_bus->payload_lock, flags);
		CAM_ERR(hw_info->log_type, "%s[%d]: Payload list is empty",
			hw_info->hw_type, wr_bus->hw_idx);
		return -ENOMEM;
	}

	evnt_param = list_first_entry(&wr_bus->payload_list,
			struct cam_common_wr_bus_th_payload,
			list);
	list_del_init(&evnt_param->list);
	spin_unlock_irqrestore(&wr_bus->payload_lock, flags);

	*th_payload = evnt_param;
	evnt_param->irq_status0 = irq_status0;
	evnt_param->irq_status1 = irq_status1;
	evnt_param->irq_status2 = irq_status2;

	CAM_DBG(hw_info->log_type,
		"%s[%d]: Top half payload: irq0=0x%x irq1=0x%x irq2=0x%x",
		hw_info->hw_type, wr_bus->hw_idx,
		evnt_param->irq_status0,
		evnt_param->irq_status1,
		evnt_param->irq_status2);

	return 0;
}

static int cam_common_bus_wr_bottom_half(uint32_t *bus_hdl, void *th_payload,
	struct cam_common_wr_bus_irq_status *irq_info)
{
	int rc = 0;
	struct cam_common_wr_bus *wr_bus = NULL;
	struct cam_common_wr_bus_hw_info *hw_info = NULL;
	struct cam_common_wr_bus_th_payload *evnt_param = NULL;

	if (!bus_hdl) {
		CAM_ERR(CAM_UTIL, "bus_hdl is NULL");
		return -EINVAL;
	}
	wr_bus = (struct cam_common_wr_bus *)bus_hdl;
	hw_info = wr_bus->hw_info;

	if (!th_payload) {
		CAM_ERR(hw_info->log_type, "%s[%d]: th_payload is NULL",
			hw_info->hw_type, wr_bus->hw_idx);
		return -EINVAL;
	}
	if (!irq_info) {
		CAM_ERR(hw_info->log_type, "%s[%d]: irq_info is NULL",
			hw_info->hw_type, wr_bus->hw_idx);
		return -EINVAL;
	}
	evnt_param = (struct cam_common_wr_bus_th_payload *)th_payload;

	if (evnt_param->irq_status0 &
		BIT(hw_info->shift_mask_info->cons_violation_bit)) {
		irq_info->error_type |= CAM_COMMON_WR_BUS_CONS_VIOLATION;
		CAM_DBG(hw_info->log_type,
			"%s[%d]: Consistency violation detected (bit %u)",
			hw_info->hw_type, wr_bus->hw_idx,
			hw_info->shift_mask_info->cons_violation_bit);
	}

	CAM_COMMON_SANITIZE_LIST_ENTRY(evnt_param, struct cam_common_wr_bus_th_payload);

	spin_lock_bh(&wr_bus->payload_lock);
	list_add_tail(&evnt_param->list, &wr_bus->payload_list);
	spin_unlock_bh(&wr_bus->payload_lock);

	CAM_DBG(hw_info->log_type, "%s[%d]: Payload enqueued to WR bus payload list",
		hw_info->hw_type, wr_bus->hw_idx);

	return rc;
}

uint32_t *cam_common_wr_bus_init(struct cam_common_wr_bus_hw_info *bus_info,
	void __iomem *hw_base, uint32_t hw_idx)
{
	struct cam_common_wr_bus *wr_bus = NULL;
	int i;

	if (!bus_info || !hw_base) {
		CAM_ERR(CAM_UTIL,
			"Invalid argument(s): bus_info=%pK hw_base=%pK",
			bus_info, hw_base);
		return NULL;
	}

	wr_bus = CAM_MEM_ZALLOC(sizeof(*wr_bus), GFP_KERNEL);
	if (!wr_bus) {
		CAM_ERR(bus_info->log_type,
			"%s[%d]: Failed to allocate cam_common_wr_bus (size=%zu)",
			bus_info->hw_type, hw_idx, sizeof(*wr_bus));
		return NULL;
	}

	wr_bus->hw_info             = bus_info;
	wr_bus->hw_base             = hw_base;
	wr_bus->hw_idx              = hw_idx;
	wr_bus->top_half_handler    = cam_common_bus_wr_top_half;
	wr_bus->bottom_half_handler = cam_common_bus_wr_bottom_half;

	INIT_LIST_HEAD(&wr_bus->ctx_list);
	INIT_LIST_HEAD(&wr_bus->payload_list);

	for (i = 0; i < CAM_COMMON_WR_BUS_PAYLOAD_MAX; i++) {
		INIT_LIST_HEAD(&wr_bus->th_payload[i].list);
		list_add_tail(&wr_bus->th_payload[i].list,
			&wr_bus->payload_list);
	}

	for (i = 0; i < CAM_COMMON_BUS_OUT_MAX; i++)
		wr_bus->client_base[i] = bus_info->wr_bus_base + bus_info->client_reg_base +
			(i * bus_info->client_reg_size);

	/* Initialise the payload protection lock */
	spin_lock_init(&wr_bus->payload_lock);

	CAM_DBG(bus_info->log_type,
		"%s[%d]: Write bus initialized",
		bus_info->hw_type, hw_idx);

	return (uint32_t *)wr_bus;
}

int cam_common_wr_bus_get_handlers(uint32_t *bus_hdl,
	CAM_COMMON_WR_BUS_TOP_HALF *top_half,
	CAM_COMMON_WR_BUS_BOTTOM_HALF *bottom_half)
{
	struct cam_common_wr_bus *wr_bus = (struct cam_common_wr_bus *)bus_hdl;

	if (!wr_bus || !top_half || !bottom_half) {
		CAM_ERR(CAM_UTIL, "Invalid argument(s)");
		return -EINVAL;
	}

	*top_half    = wr_bus->top_half_handler;
	*bottom_half = wr_bus->bottom_half_handler;

	return 0;
}

struct cam_common_wr_bus_hw_info *cam_common_wr_bus_get_caps(uint32_t *bus_hdl)
{
	struct cam_common_wr_bus *wr_bus = NULL;
	struct cam_common_wr_bus_hw_info *hw_info = NULL;
	struct cam_common_lut_info lut = {0};
	struct cam_wr_bus_hw_query_info_v1 *query = NULL;
	uint64_t valid_client_mask, client_idx;
	uint32_t valid_sub_group_mask, sub_group_id;
	uint32_t valid_src_group_mask, src_group_id;

	if (!bus_hdl) {
		CAM_ERR(CAM_UTIL, "NULL bus handle");
		return NULL;
	}
	wr_bus = (struct cam_common_wr_bus *)bus_hdl;
	hw_info = wr_bus->hw_info;

	if (!hw_info->is_hw_query_supported) {
		CAM_DBG(hw_info->log_type,
			"%s[%d]: HW query not supported, returning existing caps",
			hw_info->hw_type, wr_bus->hw_idx);
		return hw_info;
	}

	query = CAM_MEM_ZALLOC(sizeof(struct cam_wr_bus_hw_query_info_v1), GFP_KERNEL);
	if (!query) {
		CAM_ERR(hw_info->log_type, "%s[%d]: Failed to allocate query buffer",
			hw_info->hw_type, wr_bus->hw_idx);
		return hw_info;
	}

	lut.dmi_cfg = hw_info->common_reg->dmi_cfg;
	lut.dmi_data = hw_info->common_reg->dmi_data;
	lut.dmi_lut_cfg = hw_info->common_reg->dmi_lut_cfg;

	cam_common_wr_bus_read_hw_query(wr_bus->hw_base + hw_info->wr_bus_base,
		&lut, query);

	hw_info->core_caps.valid_wm_client_mask = query->client_present_0 |
		((uint64_t)query->client_present_1 << 32);

	valid_src_group_mask = query->src_present;
	while (ffs(valid_src_group_mask)) {
		src_group_id = ffs(valid_src_group_mask) - 1;

		valid_client_mask = query->src_info[src_group_id].src_client_present_0 |
					query->src_info[src_group_id].src_client_present_1;

		while (ffs(valid_client_mask)) {
			client_idx = ffs(valid_client_mask) - 1;
			hw_info->client_caps[client_idx].source_group = src_group_id;
			valid_client_mask &= ~BIT_ULL(client_idx);
		}
		valid_src_group_mask &= ~BIT_ULL(src_group_id);
	}

	valid_sub_group_mask = query->sub_grp_present;
	while (ffs(valid_sub_group_mask)) {
		sub_group_id = ffs(valid_sub_group_mask) - 1;

		valid_client_mask = query->sub_grp_info[sub_group_id].sub_grp_client_present_0 |
					query->sub_grp_info[sub_group_id].sub_grp_client_present_1;

		while (ffs(valid_client_mask)) {
			client_idx = ffs(valid_client_mask) - 1;
			hw_info->client_caps[client_idx].comp_group = sub_group_id;
			valid_client_mask &= ~BIT_ULL(client_idx);
		}
		valid_sub_group_mask &= ~BIT_ULL(sub_group_id);
	}

	valid_client_mask = hw_info->core_caps.valid_wm_client_mask;
	while (ffs(valid_client_mask)) {
		client_idx = ffs(valid_client_mask) - 1;

		hw_info->client_caps[client_idx].is_ubwc_supported =
			query->client[client_idx].info.bits.ubwc_en;

		hw_info->client_caps[client_idx].max_width =
			query->client[client_idx].linear_size.bits.max_width;

		hw_info->client_caps[client_idx].max_height =
			query->client[client_idx].linear_size.bits.max_height;

		hw_info->client_caps[client_idx].num_ctxt =
			query->client[client_idx].info.bits.client_cfg_num_context;

		hw_info->client_caps[client_idx].supported_formats =
			query->client[client_idx].linear_format.dword;

		valid_client_mask &= ~BIT_ULL(client_idx);
	}

	CAM_MEM_FREE(query);
	return hw_info;
}

uint32_t *cam_common_wr_bus_top_acquire(uint32_t *bus_hdl, uint32_t ctx_id)
{
	struct cam_common_wr_bus_context *ctx = NULL;
	struct cam_common_wr_bus *wr_bus = NULL;

	if (!bus_hdl) {
		CAM_ERR(CAM_UTIL, "Invalid bus handle (NULL)");
		return NULL;
	}
	wr_bus = (struct cam_common_wr_bus *)bus_hdl;

	/* Allocate zero initialized context */
	ctx = CAM_MEM_ZALLOC(sizeof(struct cam_common_wr_bus_context), GFP_KERNEL);
	if (!ctx) {
		CAM_ERR(wr_bus->hw_info->log_type,
			"%s[%d]: Failed to allocate WR bus context (size=%zu)",
			wr_bus->hw_info->hw_type, wr_bus->hw_idx, sizeof(*ctx));
		return NULL;
	}

	/* Initialise list heads before insertion */
	INIT_LIST_HEAD(&ctx->list);
	INIT_LIST_HEAD(&ctx->res_list);

	/* Populate context fields */
	ctx->ctx_id = ctx_id;
	ctx->bus_hdl = wr_bus;

	/* Add the new context to the bus' context list */
	list_add_tail(&ctx->list, &wr_bus->ctx_list);

	CAM_DBG(wr_bus->hw_info->log_type, "%s[%d]: Acquired WR bus for ctx_id %u",
		wr_bus->hw_info->hw_type, wr_bus->hw_idx, ctx_id);

	return (uint32_t *)ctx;
}

uint32_t cam_common_wr_bus_acquire(uint32_t *bus_ctx_hdl,
	struct cam_common_wr_bus_acquire *acquire_info)
{
	int rc = 0;
	int i, client_idx;
	uint32_t csl_res;
	struct cam_common_wr_bus_res *res = NULL;
	struct cam_common_wr_bus_context *ctx = NULL;
	struct cam_common_wr_bus *wr_bus = NULL;
	struct cam_common_wr_bus_hw_info *hw_info = NULL;
	struct cam_common_wr_bus_res_hw_info *wr_hw_info = NULL;

	if (!bus_ctx_hdl || !acquire_info) {
		CAM_ERR(CAM_UTIL, "NULL input pointer(s): bus_ctx_hdl=%pK, acquire_info=%pK",
			bus_ctx_hdl, acquire_info);
		return -EINVAL;
	}

	ctx = (struct cam_common_wr_bus_context *)bus_ctx_hdl;
	wr_bus = ctx->bus_hdl;
	hw_info = wr_bus->hw_info;
	csl_res = acquire_info->csl_res;

	if (ctx->resource_acquired_mask & BIT_ULL(csl_res % hw_info->out_res_base)) {
		CAM_ERR(hw_info->log_type,
			"%s[%d]: Port %d already acquired for ctx %d",
			hw_info->hw_type, wr_bus->hw_idx, csl_res, ctx->ctx_id);
		rc = -EINVAL;
		goto end;
	}

	if (!hw_info->is_res_sharing && (wr_bus->resource_acquired_mask &
		BIT_ULL(csl_res % hw_info->out_res_base))) {
		CAM_ERR(hw_info->log_type,
			"%s[%d]: Port %d already acquired for HW (resource sharing disabled)",
			hw_info->hw_type, wr_bus->hw_idx, csl_res);
		rc = -EINVAL;
		goto end;
	}

	for (i = 0; i < hw_info->num_out_res; i++) {
		if (hw_info->out_hw_info[i].csl_res == csl_res) {
			wr_hw_info = &hw_info->out_hw_info[i];
			break;
		}
	}
	if (!wr_hw_info) {
		CAM_ERR(hw_info->log_type,
			"%s[%d]: Requested port %d not found in HW description",
			hw_info->hw_type, wr_bus->hw_idx, csl_res);
		rc = -EINVAL;
		goto end;
	}

	for (i = 0; i < wr_hw_info->max_num_planes; i++) {
		if (!(BIT(wr_hw_info->wm_idx[i]) & hw_info->core_caps.valid_wm_client_mask)) {
			CAM_ERR(hw_info->log_type,
				"%s[%d]: WM %d not valid for port %d (valid mask 0x%X)",
				hw_info->hw_type, wr_bus->hw_idx,
				wr_hw_info->wm_idx[i], csl_res,
				hw_info->core_caps.valid_wm_client_mask);
			rc = -EINVAL;
			goto end;
		}
	}

	if (!hw_info->is_res_sharing && (wr_bus->resource_acquired_mask &
		BIT_ULL(csl_res % hw_info->out_res_base))) {
		for (i = 0; i < wr_hw_info->max_num_planes; i++) {
			client_idx = wr_hw_info->wm_idx[i];

			if (hw_info->client_caps[client_idx].num_ctxt <=
				acquire_info->hw_context_id) {
				CAM_ERR(hw_info->log_type,
					"%s[%d]: HW context ID %d exceeds supported max %d for WM %d",
					hw_info->hw_type, wr_bus->hw_idx,
					acquire_info->hw_context_id,
					hw_info->client_caps[client_idx].num_ctxt - 1,
					client_idx);
				rc = -EINVAL;
				goto end;
			}

			/* Detect duplicate acquisition for the same context */
			if (hw_info->client_caps[client_idx].num_ctxt == 1 ||
				(ctx->acquired_hw_ctx[csl_res % hw_info->out_res_base] &
				BIT(acquire_info->hw_context_id))) {
				CAM_ERR(hw_info->log_type,
					"%s[%d]: Port %d already acquired for HW context %d",
					hw_info->hw_type, wr_bus->hw_idx,
					csl_res, acquire_info->hw_context_id);
				rc = -EINVAL;
				goto end;
			}
		}
	}

	res = CAM_MEM_ZALLOC(sizeof(struct cam_common_wr_bus_res), GFP_KERNEL);
	if (!res) {
		CAM_ERR(hw_info->log_type,
			"%s[%d]: ctx: %d Failed to allocate memory for WR bus resource",
			hw_info->hw_type, wr_bus->hw_idx, ctx->ctx_id);
		rc = -ENOMEM;
		goto end;
	}

	list_add_tail(&res->list, &ctx->res_list);
	INIT_LIST_HEAD(&res->pass_list);
	res->csl_res = csl_res;

	if (!hw_info->is_res_sharing)
		wr_bus->resource_acquired_mask |= BIT_ULL(csl_res % hw_info->out_res_base);
	ctx->resource_acquired_mask |= BIT_ULL(csl_res % hw_info->out_res_base);

end:
	if (rc && res) {
		list_del(&res->list);
		CAM_MEM_FREE(res);
	}
	return rc;
}

static bool cam_common_wr_get_unpacker_alignment(uint32_t format, uint32_t log_type)
{
	bool alignment = false;

	switch (format) {
	case CAM_FORMAT_PLAIN16_10_LSB:
		alignment = true;
		CAM_DBG(log_type, "Format 0x%08X requires unpacker alignment", format);
		break;
	default:
		CAM_DBG(log_type, "Format 0x%08X does NOT require unpacker alignment", format);
		break;
	}

	return alignment;
}

static uint32_t cam_common_wr_get_unpacker_fmt(uint32_t format, uint32_t plane, uint64_t log_type)
{
	uint32_t unpacker_cfg = 0;

	switch (format) {
	case CAM_FORMAT_PLAIN128:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_PLAIN_128;
		CAM_DBG(log_type, "Format PLAIN128 -> cfg 0x%X", unpacker_cfg);
		break;
	case CAM_FORMAT_PLAIN8_10:
	case CAM_FORMAT_PLAIN8:
	case CAM_FORMAT_PLAIN16_8:
	case CAM_FORMAT_NV12:
	case CAM_FORMAT_YUV422:
	case CAM_FORMAT_UBWC_NV12:
	case CAM_FORMAT_UBWC_NV12_4R:
	case CAM_FORMAT_Y_ONLY:
	case CAM_FORMAT_PD8:
	case CAM_FORMAT_PD10:
	case CAM_FORMAT_YV12:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_PLAIN_8;
		break;
	case CAM_FORMAT_NV21:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_PLAIN_8;
		if (plane == 1)
			unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_PLAIN_8_ODD_EVEN;
		break;
	case CAM_FORMAT_PLAIN16_10:
	case CAM_FORMAT_YUV422_10:
	case CAM_FORMAT_UBWC_P010:
	case CAM_FORMAT_UBWC_P210:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_PLAIN_16_10BPP;
		break;
	case CAM_FORMAT_PLAIN16_12:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_PLAIN_16_12BPP;
		break;
	case CAM_FORMAT_PLAIN16_14:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_PLAIN_16_14BPP;
		break;
	case CAM_FORMAT_YUV422_PLAIN16:
	case CAM_FORMAT_PLAIN16_16:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_PLAIN_16_16BPP;
		break;
	case CAM_FORMAT_PLAIN32_20:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_PLAIN_32_20BPP;
		break;
	case CAM_FORMAT_PLAIN32:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_PLAIN_32;
		break;
	case CAM_FORMAT_PLAIN64:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_PLAIN_64;
		break;
	case CAM_FORMAT_GBR_UBWC_TP10:
	case CAM_FORMAT_GBR_TP10:
	case CAM_FORMAT_BAYER_UBWC_TP10:
	case CAM_FORMAT_TP10:
	case CAM_FORMAT_UBWC_TP10:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_TP_10;
		break;
	case CAM_FORMAT_MIPI_RAW_10:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_MIPI10;
		break;
	case CAM_FORMAT_MIPI_RAW_12:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_MIPI12;
		break;
	case CAM_FORMAT_MIPI_RAW_14:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_MIPI14;
		break;
	case CAM_FORMAT_MIPI_RAW_20:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_MIPI20;
		break;
	case CAM_FORMAT_PLAIN8_SWAP:
		unpacker_cfg = CAM_COMMON_BUS_PACKER_FMT_PLAIN_8_ODD_EVEN;
		break;
	default:
		CAM_ERR(log_type, "Unsupported format %u (plane %u)", format, plane);
		return CAM_COMMON_BUS_PACKER_FMT_PLAIN_128;
	}

	CAM_DBG(log_type, "Format %u plane %d cfg 0x%X", format, plane, unpacker_cfg);
	return unpacker_cfg;
}

static void *cam_common_bus_wr_get_usr_ptr(struct cam_common_buf_cfg *buf_cfg,
	size_t expected_size, uint64_t log_type)
{
	void *usr_ptr = NULL;
	uintptr_t cpu_addr = 0;
	size_t buf_size = 0;
	int rc = 0;

	if (!buf_cfg) {
		CAM_ERR(log_type, "NULL buf_cfg");
		return ERR_PTR(-EINVAL);
	}

	if (buf_cfg->handle_type == CAM_HANDLE_MEM_HANDLE) {
		rc = cam_mem_get_cpu_buf(buf_cfg->mem_handle, &cpu_addr, &buf_size);
		if (rc) {
			CAM_ERR(log_type,
				"cam_mem_get_cpu_buf failed rc=%d, handle=%pK",
				rc, buf_cfg->mem_handle);
			return ERR_PTR(rc);
		}

		if (buf_cfg->offset + expected_size > buf_size) {
			CAM_ERR(log_type,
				"Size less than expected, expected size %d offset %d buff size %d",
				expected_size, buf_cfg->offset, buf_cfg->size);
			cam_mem_put_cpu_buf(buf_cfg->mem_handle);
			return ERR_PTR(-EINVAL);
		}

		usr_ptr = (void *)cpu_addr;
		goto out;
	}

	if (buf_cfg->handle_type == CAM_HANDLE_USER_POINTER) {
		if (buf_cfg->size < expected_size) {
			CAM_ERR(log_type, "Size not valid expected %d actual %d",
				expected_size, buf_cfg->size);
			return ERR_PTR(-EINVAL);
		}

		usr_ptr = CAM_MEM_ZALLOC(expected_size, GFP_KERNEL);
		if (!usr_ptr) {
			CAM_ERR(log_type, "CAM_MEM_ZALLOC failed for %zu bytes", expected_size);
			return ERR_PTR(-ENOMEM);
		}

		/* Copy data from user space */
		if (copy_from_user(usr_ptr,
				u64_to_user_ptr(buf_cfg->mem_handle),
				expected_size)) {
			CAM_ERR(log_type, "copy_from_user failed");
			CAM_MEM_FREE(usr_ptr);
			return ERR_PTR(-EFAULT);
		}
		goto out;
	}

	CAM_ERR(log_type, "Invalid handle_type %d", buf_cfg->handle_type);
	return ERR_PTR(-EINVAL);
out:
	return usr_ptr;
}

static int cam_common_wr_bus_syscache_update(uint32_t *bus_ctx_hdl,
	struct cam_common_buf_cfg *syscache_cfg_buf,
	struct cam_common_bus_pass_cfg *pass_cfg,
	struct cam_common_wr_bus_res_hw_info *wr_hw_info)
{
	int rc = 0;
	struct cam_common_wr_bus_context *ctx = NULL;
	struct cam_common_wr_bus_reg_val_info *reg_val_info = NULL;
	struct cam_common_sys_cache_cfg *sys_cache_info = NULL;
	struct cam_common_wr_bus_shift_mask_info *shift_mask_info = NULL;
	struct cam_common_wr_bus_reg_offset_bus_client *client_reg = NULL;
	void *usr_ptr = NULL;
	uint32_t sys_cache_cfg = 0;
	uint32_t i, j = 0, wm_idx, client_base;

	if (!bus_ctx_hdl || !syscache_cfg_buf || !pass_cfg || !wr_hw_info) {
		CAM_ERR(CAM_UTIL,
			"Null pointer argument(s): bus_ctx_hdl=%pK syscache_cfg_buf=%pK pass_cfg=%pK wr_hw_info=%pK",
			bus_ctx_hdl, syscache_cfg_buf, pass_cfg, wr_hw_info);
		return -EINVAL;
	}

	ctx = (struct cam_common_wr_bus_context *)bus_ctx_hdl;
	shift_mask_info = ctx->bus_hdl->hw_info->shift_mask_info;
	client_reg = ctx->bus_hdl->hw_info->bus_client_reg;
	reg_val_info = &pass_cfg->sys_cache_info;

	if (!reg_val_info) {
		CAM_ERR(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d Invalid pass_cfg->sys_cache_info",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id);
		return -EINVAL;
	}

	usr_ptr = cam_common_bus_wr_get_usr_ptr(syscache_cfg_buf,
			sizeof(struct cam_common_sys_cache_cfg), ctx->bus_hdl->hw_info->log_type);
	if (IS_ERR(usr_ptr)) {
		rc = PTR_ERR(usr_ptr);
		CAM_ERR(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d Failed to get user pointer, rc=%d",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, rc);
		return rc;
	}
	sys_cache_info = (struct cam_common_sys_cache_cfg *)usr_ptr;

	sys_cache_cfg |= (sys_cache_info->cache_alloc &  shift_mask_info->syscache_alloc_mask)
		<< shift_mask_info->syscache_alloc_shift;
	sys_cache_cfg |= (sys_cache_info->cache_index & shift_mask_info->syscache_index_mask)
		<< shift_mask_info->syscache_index_shift;
	sys_cache_cfg |= (sys_cache_info->cache_trtype & shift_mask_info->syscache_trtype_mask)
		<< shift_mask_info->syscache_trtype_shift;

	if (sys_cache_info->cache_min_foot_print)
		sys_cache_cfg |= BIT(shift_mask_info->syscache_min_foot_print_bit);

	CAM_DBG(ctx->bus_hdl->hw_info->log_type,
		"%s[%d]: ctx: %d SysCache cfg: alloc=%u idx=%u trtype=%u min_fp=%u => 0x%08X",
		ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
		ctx->ctx_id, sys_cache_info->cache_alloc, sys_cache_info->cache_index,
		sys_cache_info->cache_trtype, sys_cache_info->cache_min_foot_print, sys_cache_cfg);

	for (i = 0; i < wr_hw_info->max_num_planes; i++) {
		wm_idx = wr_hw_info->wm_idx[i];
		client_base = ctx->bus_hdl->client_base[wm_idx];

		CAM_WR_BUS_ADD_REG_VAL_PAIR(reg_val_info->reg_val_pair,
			MAX_REG_VAL_PAIR_SIZE, j,
			client_base + client_reg->system_cache_cfg,
			sys_cache_cfg);
	}

	reg_val_info->num_val = j;
	reg_val_info->is_valid = true;

	if (syscache_cfg_buf->handle_type == CAM_HANDLE_MEM_HANDLE)
		cam_mem_put_cpu_buf(syscache_cfg_buf->mem_handle);
	else if (syscache_cfg_buf->handle_type == CAM_HANDLE_USER_POINTER)
		CAM_MEM_FREE(usr_ptr);
	return 0;
}

int cam_common_bus_wr_get_mode(uint32_t mode,
	uint64_t log_type)
{
	switch (mode) {
	case CAM_COMMON_BUS_WR_MODE_LINE_BASED:
		return 0;
	case CAM_COMMON_BUS_WR_MODE_INDEX_BASED:
		return 2;
	case CAM_COMMON_BUS_WR_MODE_FRAME_BASED:
		return 1;
	default:
		CAM_WARN(log_type,
			"Unsupported bus write mode %u, defaulting to frame based", mode);
		return 1;
	}
}

uint32_t cam_common_bus_wr_get_ubwc_cfa_format_val(
	uint32_t fmt,
	uint32_t *ubwc_cfa_format_val,
	uint32_t num_entries,
	uint64_t log_type)
{
	if (!ubwc_cfa_format_val) {
		CAM_ERR(log_type,
			"NULL ubwc_cfa_format_val array pointer, defaulting to 1x1");
		return CAM_UBWC_CFA_FORMAT_1x1;
	}

	if (fmt >= num_entries) {
		CAM_WARN(log_type,
			"Unsupported UBWC CFA format %u, defaulting to 1x1", fmt);
		return ubwc_cfa_format_val[CAM_UBWC_CFA_FORMAT_1x1];
	}

	return ubwc_cfa_format_val[fmt];
}

uint32_t cam_common_bus_wr_get_ubwc_bpp_indicator_val(
	uint32_t bpp,
	uint32_t *bpp_indicator_val,
	uint32_t num_entries,
	uint64_t log_type)
{
	if (!bpp_indicator_val) {
		CAM_ERR(log_type,
			"NULL bpp_indicator array pointer, defaulting to 10bpp");
		return CAM_UBWC_BPP_10;
	}

	if (bpp >= num_entries) {
		CAM_WARN(log_type,
			"Unsupported UBWC BPP %u, defaulting to 10bpp", bpp);
		return bpp_indicator_val[CAM_UBWC_BPP_10];
	}

	return bpp_indicator_val[bpp];
}

uint32_t cam_common_bus_wr_get_ubwc_lossy_mode_val(
	uint32_t lossy_mode,
	uint32_t *lossy_mode_val,
	uint32_t num_entries,
	uint64_t log_type)
{
	if (!lossy_mode_val) {
		CAM_ERR(log_type,
			"NULL lossy_mode_val array pointer, defaulting to lossless");
		return CAM_UBWC_LOSSY_MODE_LOSSLESS;
	}

	if (lossy_mode >= num_entries) {
		CAM_WARN(log_type,
			"Unsupported UBWC lossy mode %u, defaulting to lossless",
			lossy_mode);
		return lossy_mode_val[CAM_UBWC_LOSSY_MODE_LOSSLESS];
	}

	return lossy_mode_val[lossy_mode];
}

uint32_t cam_common_bus_wr_get_ubwc_ver_val(
	uint32_t ver,
	const uint32_t *ubwc_ver_val,
	uint32_t num_entries,
	union cam_bus_wr_ubwc_ver ver_supported,
	uint64_t log_type)
{
	if (!ubwc_ver_val) {
		CAM_ERR(log_type,
			"NULL ubwc_ver_val array pointer, defaulting to UBWC 3.0");
		return CAM_UBWC_VER_3_0;
	}

	if (ver >= num_entries || !(ver_supported.dword & BIT(ver))) {
		CAM_WARN(log_type,
			"Unsupported UBWC version %u, defaulting to UBWC 3.0", ver);
		return ubwc_ver_val[CAM_UBWC_VER_3_0];
	}

	return ubwc_ver_val[ver];
}

uint32_t cam_common_bus_wr_get_ubwc_format_val(
	uint32_t fmt,
	const uint32_t *ubwc_format_val,
	uint32_t num_entries,
	union cam_bus_wr_ubwc_format ubwc_format_supported,
	uint64_t log_type)
{
	if (!ubwc_format_val) {
		CAM_ERR(log_type,
			"NULL ubwc_format_val array pointer, defaulting to NV12_Y");
		return CAM_UBWC_FORMAT_NV12_Y;
	}

	if (fmt >= num_entries ||
		!((ubwc_format_supported.dword >> fmt) & 1)) {
		CAM_WARN(log_type,
			"Unsupported UBWC format %u, defaulting to NV12_Y", fmt);
		return ubwc_format_val[CAM_UBWC_FORMAT_NV12_Y];
	}

	return ubwc_format_val[fmt];
}

static int cam_common_wr_bus_streamcfg_update(uint32_t *bus_ctx_hdl,
	struct cam_common_buf_cfg *stream_cfg_buf,
	struct cam_common_bus_pass_cfg *pass_cfg,
	struct cam_common_wr_bus_res_hw_info *wr_hw_info)
{
	int rc = 0;
	struct cam_common_wr_bus_context *ctx = NULL;
	struct cam_common_wr_bus_reg_val_info *reg_val_info = NULL;
	struct cam_common_wr_stream_cfg *stream_cfg = NULL;
	struct cam_common_wr_planar_stream_cfg *stream_plane_cfg = NULL;
	struct cam_common_wr_bus_shift_mask_info *shift_mask_info = NULL;
	struct cam_common_wr_bus_reg_offset_bus_client *client_reg = NULL;
	void *usr_ptr = NULL;
	uint32_t val = 0, i = 0, j = 0, wm_idx = 0, client_base = 0;

	if (!bus_ctx_hdl || !stream_cfg_buf || !pass_cfg || !wr_hw_info) {
		CAM_ERR(CAM_UTIL,
			"Null pointer argument(s): bus_ctx_hdl=%pK stream_cfg_buf=%pK pass_cfg=%pK wr_hw_info=%pK",
			bus_ctx_hdl, stream_cfg_buf, pass_cfg, wr_hw_info);
		return -EINVAL;
	}

	ctx = (struct cam_common_wr_bus_context *)bus_ctx_hdl;
	shift_mask_info = ctx->bus_hdl->hw_info->shift_mask_info;
	client_reg = ctx->bus_hdl->hw_info->bus_client_reg;
	reg_val_info = &pass_cfg->stream_cfg;

	usr_ptr = cam_common_bus_wr_get_usr_ptr(stream_cfg_buf,
			sizeof(struct cam_common_wr_stream_cfg), ctx->bus_hdl->hw_info->log_type);
	if (IS_ERR(usr_ptr)) {
		rc = PTR_ERR(usr_ptr);
		CAM_ERR(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d Failed to get user pointer, rc=%d",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, rc);
		return rc;
	}
	stream_cfg = (struct cam_common_wr_stream_cfg *)usr_ptr;

	if (stream_cfg->num_valid_planes > wr_hw_info->max_num_planes) {
		CAM_ERR(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d res 0x%x num_valid_planes %u exceeds max supported %u",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, wr_hw_info->csl_res, stream_cfg->num_valid_planes,
			wr_hw_info->max_num_planes);
		rc = -EINVAL;
		goto end;
	}
	CAM_DBG(ctx->bus_hdl->hw_info->log_type,
		"%s[%d]: ctx: %d res: 0x%x Processing %u plane(s)",
		ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
		ctx->ctx_id, wr_hw_info->csl_res, stream_cfg->num_valid_planes);

	for (i = 0; i < stream_cfg->num_valid_planes; i++) {
		wm_idx = wr_hw_info->wm_idx[i];
		client_base = ctx->bus_hdl->client_base[wm_idx];
		stream_plane_cfg = &stream_cfg->stream_cfg[i];
		val = 0;

		if (stream_plane_cfg->wm_enable == CAM_IFACE_CTRL_ENABLE)
			val |= BIT(shift_mask_info->client_en_bit);
		if (stream_plane_cfg->feature_en_mask & CAM_COMMON_WR_VIRTUAL_FRAME_EN)
			val |= BIT(shift_mask_info->virtual_frame_en_bit);
		val |= (cam_common_bus_wr_get_mode(stream_plane_cfg->mode,
			ctx->bus_hdl->hw_info->log_type)) << shift_mask_info->client_mode_shift;
		val |= BIT(shift_mask_info->cons_chk_en_bit);

		CAM_WR_BUS_ADD_REG_VAL_PAIR(reg_val_info->reg_val_pair,
			MAX_REG_VAL_PAIR_SIZE, j,
			client_base + client_reg->core_cfg, val);
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d res: 0x%x Plane %u core_cfg=0x%08x",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, wr_hw_info->csl_res, i, val);

		val = 0;
		val |= stream_plane_cfg->image_width  << shift_mask_info->width_shift;
		val |= stream_plane_cfg->image_height << shift_mask_info->height_shift;

		CAM_WR_BUS_ADD_REG_VAL_PAIR(reg_val_info->reg_val_pair,
			MAX_REG_VAL_PAIR_SIZE, j,
			client_base + client_reg->image_cfg_0,
			val);
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d res: 0x%x Plane %u image_cfg_0(dim)=0x%x",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, wr_hw_info->csl_res, i, val);

		CAM_WR_BUS_ADD_REG_VAL_PAIR(reg_val_info->reg_val_pair,
			MAX_REG_VAL_PAIR_SIZE, j,
			client_base + client_reg->image_cfg_2,
			stream_plane_cfg->image_stride);
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d res: 0x%x Plane %u image_cfg_2(stride)=0x%x",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, wr_hw_info->csl_res, i, stream_plane_cfg->image_stride);

		val = cam_common_wr_get_unpacker_fmt(stream_plane_cfg->format, i,
			ctx->bus_hdl->hw_info->log_type);
		if (cam_common_wr_get_unpacker_alignment(stream_plane_cfg->format,
			ctx->bus_hdl->hw_info->log_type))
			val |= BIT(shift_mask_info->alignment_bit);

		CAM_WR_BUS_ADD_REG_VAL_PAIR(reg_val_info->reg_val_pair,
			MAX_REG_VAL_PAIR_SIZE, j,
			client_base + client_reg->packer_cfg,
			val);
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d res: 0x%x Plane %u packer_cfg=0x%08x",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, wr_hw_info->csl_res, i, val);
	}

	pass_cfg->num_planes = stream_cfg->num_valid_planes;
	pass_cfg->stream_cfg.num_val = j;
	reg_val_info->is_valid = true;

end:
	if (stream_cfg_buf->handle_type == CAM_HANDLE_MEM_HANDLE)
		cam_mem_put_cpu_buf(stream_cfg_buf->mem_handle);
	else if (stream_cfg_buf->handle_type == CAM_HANDLE_USER_POINTER)
		CAM_MEM_FREE(usr_ptr);
	return rc;
}

static int cam_common_wr_bus_stripe_update(uint32_t *bus_ctx_hdl,
	struct cam_common_buf_cfg *stripe_cfg_buf,
	struct cam_common_bus_pass_cfg *pass_cfg,
	struct cam_common_wr_bus_res_hw_info *wr_hw_info)
{
	int rc = 0;
	uint32_t i, k, j;
	uint32_t wm_idx, client_base, val;
	void *usr_ptr = NULL;
	struct cam_common_wr_bus_context *ctx = NULL;
	struct cam_common_wr_bus_reg_val_info *reg_val_info = NULL;
	struct cam_common_striping_cfg *striping_cfg = NULL;
	struct cam_common_striping_port_info *stripe_info = NULL;
	struct cam_common_wr_bus_shift_mask_info *shift_mask_info = NULL;
	struct cam_common_wr_bus_reg_offset_bus_client *client_reg = NULL;
	uint32_t *reg_val_pair = NULL;

	if (!bus_ctx_hdl || !stripe_cfg_buf || !pass_cfg || !wr_hw_info) {
		CAM_ERR(CAM_UTIL,
			"Null argument(s): bus_ctx_hdl=%pK stripe_cfg_buf=%pK pass_cfg=%pK wr_hw_info=%pK",
			bus_ctx_hdl, stripe_cfg_buf, pass_cfg, wr_hw_info);
		return -EINVAL;
	}

	ctx = (struct cam_common_wr_bus_context *)bus_ctx_hdl;
	shift_mask_info = ctx->bus_hdl->hw_info->shift_mask_info;
	client_reg = ctx->bus_hdl->hw_info->bus_client_reg;
	usr_ptr = cam_common_bus_wr_get_usr_ptr(stripe_cfg_buf,
			sizeof(struct cam_common_striping_cfg), ctx->bus_hdl->hw_info->log_type);
	if (IS_ERR(usr_ptr)) {
		rc = PTR_ERR(usr_ptr);
		CAM_ERR(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d Failed to get user pointer, rc=%d",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, rc);
		return rc;
	}
	striping_cfg = (struct cam_common_striping_cfg *)usr_ptr;
	pass_cfg->stripe_cfg.num_stripes = striping_cfg->num_stripes;

	for (i = 0; i < striping_cfg->num_stripes; i++) {
		if (!pass_cfg->stripe_cfg.stripe_info[i]) {
			pass_cfg->stripe_cfg.stripe_info[i] =
				CAM_MEM_ZALLOC(sizeof(struct cam_common_wr_bus_reg_val_info),
						GFP_KERNEL);
			if (!pass_cfg->stripe_cfg.stripe_info[i]) {
				CAM_ERR(ctx->bus_hdl->hw_info->log_type,
					"%s[%d]: ctx: %d res: 0x%x Failed to allocate reg_val_info for stripe %u",
					ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
					ctx->ctx_id, wr_hw_info->csl_res, i);
				rc = -ENOMEM;
				goto err_cleanup;
			}
		}
		reg_val_info = pass_cfg->stripe_cfg.stripe_info[i];
		reg_val_pair = reg_val_info->reg_val_pair;

		j = 0;
		for (k = 0; k < pass_cfg->num_planes; k++) {
			wm_idx = wr_hw_info->wm_idx[k];
			client_base = ctx->bus_hdl->client_base[wm_idx];
			stripe_info = &striping_cfg->stripe_info[k][i];

			CAM_WR_BUS_ADD_REG_VAL_PAIR(reg_val_info->reg_val_pair,
				MAX_REG_VAL_PAIR_SIZE, j,
				client_base + client_reg->addr_cfg,
				stripe_info->offset);

			val = 0;
			val |= stripe_info->width  << shift_mask_info->width_shift;
			val |= stripe_info->height << shift_mask_info->height_shift;
			CAM_WR_BUS_ADD_REG_VAL_PAIR(reg_val_info->reg_val_pair,
				MAX_REG_VAL_PAIR_SIZE, j,
				client_base + client_reg->image_cfg_0,
				val);

			CAM_WR_BUS_ADD_REG_VAL_PAIR(reg_val_info->reg_val_pair,
				MAX_REG_VAL_PAIR_SIZE, j,
				client_base + client_reg->image_cfg_1,
				stripe_info->x_init);
		}

		pass_cfg->stripe_cfg.stripe_info[i]->num_val = j;
		reg_val_info->is_valid = true;
	}
	if (stripe_cfg_buf->handle_type == CAM_HANDLE_MEM_HANDLE)
		cam_mem_put_cpu_buf(stripe_cfg_buf->mem_handle);
	else if (stripe_cfg_buf->handle_type == CAM_HANDLE_USER_POINTER)
		CAM_MEM_FREE(usr_ptr);
	return 0;
err_cleanup:
	for (i = 0; i < striping_cfg->num_stripes; i++) {
		if (pass_cfg->stripe_cfg.stripe_info[i]) {
			CAM_MEM_FREE(pass_cfg->stripe_cfg.stripe_info[i]);
			pass_cfg->stripe_cfg.stripe_info[i] = NULL;
		}
	}
	if (stripe_cfg_buf->handle_type == CAM_HANDLE_MEM_HANDLE)
		cam_mem_put_cpu_buf(stripe_cfg_buf->mem_handle);
	else if (stripe_cfg_buf->handle_type == CAM_HANDLE_USER_POINTER)
		CAM_MEM_FREE(usr_ptr);
	return rc;
}

static int cam_common_wr_bus_ubwc_update(uint32_t *bus_ctx_hdl,
	struct cam_common_buf_cfg *ubwc_cfg_buf,
	struct cam_common_bus_pass_cfg *pass_cfg,
	struct cam_common_wr_bus_res_hw_info *wr_hw_info)
{
	int rc = 0;
	uint32_t i, j = 0;
	uint32_t wm_idx, client_base, val;
	struct cam_common_wr_bus_context *ctx = NULL;
	struct cam_common_wr_bus_reg_val_info *reg_val_info = NULL;
	struct cam_common_wr_ubwc_cfg *ubwc_cfg = NULL;
	struct cam_common_wr_ubwc_planar_cfg *ubwc_planar_cfg = NULL;
	struct cam_common_wr_bus_shift_mask_info *shift_mask_info = NULL;
	struct cam_common_wr_bus_reg_offset_bus_client *client_reg = NULL;
	void *usr_ptr = NULL;

	if (!bus_ctx_hdl || !ubwc_cfg_buf || !pass_cfg || !wr_hw_info) {
		CAM_ERR(CAM_UTIL,
			"Null argument(s): bus_ctx_hdl=%pK ubwc_cfg_buf=%pK pass_cfg=%pK wr_hw_info=%pK",
			bus_ctx_hdl, ubwc_cfg_buf, pass_cfg, wr_hw_info);
		return -EINVAL;
	}

	ctx = (struct cam_common_wr_bus_context *)bus_ctx_hdl;
	reg_val_info = &pass_cfg->ubwc_cfg;
	shift_mask_info = ctx->bus_hdl->hw_info->shift_mask_info;
	client_reg = ctx->bus_hdl->hw_info->bus_client_reg;
	usr_ptr = cam_common_bus_wr_get_usr_ptr(ubwc_cfg_buf,
			sizeof(struct cam_common_wr_ubwc_cfg), ctx->bus_hdl->hw_info->log_type);

	if (IS_ERR(usr_ptr)) {
		rc = PTR_ERR(usr_ptr);
		CAM_ERR(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d Failed to get user pointer, rc=%d",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, rc);
		return rc;
	}
	ubwc_cfg = (struct cam_common_wr_ubwc_cfg *)usr_ptr;

	if (ubwc_cfg->num_valid_planes > wr_hw_info->max_num_planes) {
		CAM_ERR(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d res: 0x%x Invalid number of planes %u (max %u)",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, wr_hw_info->csl_res, ubwc_cfg->num_valid_planes,
			wr_hw_info->max_num_planes);
		rc = -EINVAL;
		goto end;
	}
	CAM_DBG(ctx->bus_hdl->hw_info->log_type,
		"%s[%d]: ctx: %d res: 0x%x Processing %u UBWC planes",
		ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
		ctx->ctx_id, wr_hw_info->csl_res, ubwc_cfg->num_valid_planes);

	for (i = 0; i < ubwc_cfg->num_valid_planes; i++) {
		ubwc_planar_cfg = &ubwc_cfg->ubwc_cfg[i];
		wm_idx = wr_hw_info->wm_idx[i];
		client_base = ctx->bus_hdl->client_base[wm_idx];

		/* UBWC mode configuration */
		val = 0;
		if (ubwc_planar_cfg->ubwc_en == CAM_IFACE_CTRL_ENABLE)
			val |= BIT(shift_mask_info->ubwc_en_bit);
		if (ubwc_planar_cfg->compress_en == CAM_IFACE_CTRL_ENABLE)
			val |= BIT(shift_mask_info->ubwc_compress_en_bit);
		val |= (ubwc_planar_cfg->format_desc & shift_mask_info->ubwc_format_desc_mask)
			<< shift_mask_info->ubwc_format_desc_shift;
		val |= (ubwc_planar_cfg->bpp_indicator & shift_mask_info->ubwc_bpp_indicator_mask)
			<< shift_mask_info->ubwc_bpp_indicator_shift;
		val |= (ubwc_planar_cfg->ubwc_format & shift_mask_info->ubwc_format_mask)
			<< shift_mask_info->ubwc_format_shift;

		CAM_WR_BUS_ADD_REG_VAL_PAIR(reg_val_info->reg_val_pair,
			MAX_REG_VAL_PAIR_SIZE, j,
			client_base + client_reg->ubwc_mode_cfg,
			val);
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d res: 0x%x Plane %u: UBWC_MODE_CFG=0x%x",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, wr_hw_info->csl_res, i, val);

		CAM_WR_BUS_ADD_REG_VAL_PAIR(reg_val_info->reg_val_pair,
			MAX_REG_VAL_PAIR_SIZE, j,
			client_base + client_reg->ubwc_meta_cfg,
			ubwc_planar_cfg->meta_stride);
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d res: 0x%x Plane %u: UBWC_META_CFG=0x%x",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, wr_hw_info->csl_res, i,
			ubwc_planar_cfg->meta_stride);

		val = 0;
		val |= ubwc_planar_cfg->gen_stats_en << shift_mask_info->ubwc_gen_stats_bit;
		val |= ubwc_planar_cfg->stats_reset << shift_mask_info->ubwc_stats_rst_bit;
		CAM_WR_BUS_ADD_REG_VAL_PAIR(reg_val_info->reg_val_pair,
			MAX_REG_VAL_PAIR_SIZE, j,
			client_base + client_reg->ubwc_stats_ctrl,
			val);
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d res: 0x%x Plane %u: UBWC_STATS_CTRL=0x%x",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, wr_hw_info->csl_res, i, val);

		val = 0;
		val |= (ubwc_planar_cfg->ubwc_ver & shift_mask_info->ubwc_ver_mask)
			<< shift_mask_info->ubwc_ver_shift;
		val |= ubwc_planar_cfg->lossy_mode << shift_mask_info->ubwc_lossy_mode_bit;
		CAM_WR_BUS_ADD_REG_VAL_PAIR(reg_val_info->reg_val_pair,
			MAX_REG_VAL_PAIR_SIZE, j,
			client_base + client_reg->ubwc_ctrl_2,
			val);
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d res: 0x%x Plane %u: UBWC_CTRL_2=0x%x",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, wr_hw_info->csl_res, i, val);

		val = 0;
		val |= (ubwc_planar_cfg->min_delta_dark[0] &
			shift_mask_info->ubwc_min_delta_dark0_mask)
			<< shift_mask_info->ubwc_min_delta_dark0_shift;
		val |= (ubwc_planar_cfg->min_delta_dark[1] &
			shift_mask_info->ubwc_min_delta_dark1_mask)
			<< shift_mask_info->ubwc_min_delta_dark1_shift;
		val |= (ubwc_planar_cfg->min_delta_dark[2] &
			shift_mask_info->ubwc_min_delta_dark2_mask)
			<< shift_mask_info->ubwc_min_delta_dark2_shift;
		CAM_WR_BUS_ADD_REG_VAL_PAIR(reg_val_info->reg_val_pair,
			MAX_REG_VAL_PAIR_SIZE, j,
			client_base + client_reg->ubwc_threshold_lossy_0,
			val);
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d res: 0x%x Plane %u: UBWC_THRESHOLD_LOSSY_0=0x%08x",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, wr_hw_info->csl_res, i, val);

		val = 0;
		val |= (ubwc_planar_cfg->count_thresh_min &
			shift_mask_info->ubwc_min_delta_bright0_mask)
			<< shift_mask_info->ubwc_min_delta_bright0_shift;
		val |= (ubwc_planar_cfg->bright_delta_dark[1] &
			shift_mask_info->ubwc_min_delta_bright1_mask)
			<< shift_mask_info->ubwc_min_delta_bright1_shift;
		val |= (ubwc_planar_cfg->bright_delta_dark[2] &
			shift_mask_info->ubwc_min_delta_bright2_mask)
			<< shift_mask_info->ubwc_min_delta_bright2_shift;
		CAM_WR_BUS_ADD_REG_VAL_PAIR(reg_val_info->reg_val_pair,
			MAX_REG_VAL_PAIR_SIZE, j,
			client_base + client_reg->ubwc_threshold_lossy_1,
			val);
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d res: 0x%x Plane %u: UBWC_THRESHOLD_LOSSY_1=0x%08x",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, wr_hw_info->csl_res, i, val);

		val = 0;
		val |= (ubwc_planar_cfg->count_thresh_min &
			shift_mask_info->ubwc_count_thresh_min_mask)
			<< shift_mask_info->ubwc_count_thresh_min_shift;
		val |= (ubwc_planar_cfg->lossy_init &
			shift_mask_info->ubwc_lossy_init_val_mask)
			<< shift_mask_info->ubwc_lossy_init_val_shift;
		CAM_WR_BUS_ADD_REG_VAL_PAIR(reg_val_info->reg_val_pair,
			MAX_REG_VAL_PAIR_SIZE, j,
			client_base + client_reg->ubwc_offset_variance_lossy,
			val);
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d res: 0x%x Plane %u: UBWC_OFFSET_VARIABNCE_LOSSY=0x%08x",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, wr_hw_info->csl_res, i, val);
	}

	pass_cfg->ubwc_cfg.num_val = j;
	reg_val_info->is_valid = true;
	CAM_DBG(ctx->bus_hdl->hw_info->log_type,
		"%s[%d]: ctx: %d res: 0x%x UBWC register/value array populated with %u entries",
		ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
		ctx->ctx_id, wr_hw_info->csl_res, j);

end:
	if (ubwc_cfg_buf->handle_type == CAM_HANDLE_MEM_HANDLE)
		cam_mem_put_cpu_buf(ubwc_cfg_buf->mem_handle);
	else if (ubwc_cfg_buf->handle_type == CAM_HANDLE_USER_POINTER)
		CAM_MEM_FREE(usr_ptr);
	return rc;
}

static int cam_common_wr_bus_update_cdm_buf(uint32_t num_regval_pairs, uint32_t remaining_size,
	uint32_t *reg_val_pair, uint32_t *cmd_buf_addr, uint32_t *used_words,
	struct cam_cdm_utils_ops *cdm_util_ops, uint64_t log_type)
{
	*used_words = cdm_util_ops->cdm_required_size_reg_random(
		num_regval_pairs);

	/* cdm util returns dwords, need to convert to bytes */
	if ((*used_words * 4) > remaining_size) {
		CAM_ERR(log_type,
			"Failed buf size:%d insufficient, expected size:%d",
			remaining_size, *used_words);
		return -ENOMEM;
	}
	cdm_util_ops->cdm_write_regrandom(
		cmd_buf_addr, num_regval_pairs, reg_val_pair);
	return 0;
}

int cam_common_wr_bus_disable_all_wm(uint32_t *bus_ctx_hdl,
	struct cam_common_wr_bus_dis_cmd *disable_cmd)
{
	struct cam_common_wr_bus_context *ctx = NULL;
	struct cam_common_wr_bus         *wr_bus = NULL;
	int                               j = 0, num_regval_pairs, size, rc = 0;
	int                               regval_pair[48];
	uint32_t                         *cmd_buf_addr, client_idx, client_base;
	uint64_t                          valid_mask;
	struct cam_cdm_utils_ops         *cdm_util_ops = NULL;

	if (!bus_ctx_hdl || !disable_cmd) {
		CAM_ERR(CAM_UTIL, "NULL pointer(s): bus_ctx_hdl=%pK, go_cmd=%pK",
			bus_ctx_hdl, disable_cmd);
		return -EINVAL;
	}

	ctx = (struct cam_common_wr_bus_context *) bus_ctx_hdl;
	wr_bus = ctx->bus_hdl;
	cdm_util_ops = (struct cam_cdm_utils_ops *)disable_cmd->cdm_ops;
	valid_mask = wr_bus->hw_info->core_caps.valid_wm_client_mask;
	while (valid_mask) {
		client_idx = ffs(valid_mask) - 1;
		client_base = ctx->bus_hdl->client_base[client_idx];
		regval_pair[j++] = client_base + wr_bus->hw_info->bus_client_reg->core_cfg;
		regval_pair[j++] = 0;
		valid_mask &= ~BIT_ULL(client_idx);
		CAM_DBG(wr_bus->hw_info->log_type, "%s[%d]: Disabling client %d ctx %d",
			wr_bus->hw_info->hw_type, wr_bus->hw_idx,
			client_idx, ctx->ctx_id);
	}

	num_regval_pairs = j / 2;
	cmd_buf_addr = disable_cmd->cpu_addr;

	if (num_regval_pairs) {
		rc = cam_common_wr_bus_update_cdm_buf(num_regval_pairs,
			disable_cmd->remaining_size, regval_pair,
			cmd_buf_addr, &size, cdm_util_ops, ctx->bus_hdl->hw_info->log_type);
		if (rc) {
			CAM_ERR(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: ctx %d cmd buffer packing failed for disable_wm",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				ctx->ctx_id);
			return rc;
		}
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx %d cmd buffer packed for disable_wm num_regval_pair %d",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, num_regval_pairs);
		disable_cmd->size = size;
		disable_cmd->remaining_size -= (size*4);
		cam_common_wr_bus_try_dump_pairs(disable_cmd->dump_addr,
			disable_cmd->remaining_dump_size, regval_pair, (size_t)j,
			ctx->bus_hdl->hw_info->log_type, ctx->ctx_id);
	}
	return 0;
}

static int cam_common_wr_bus_wm_update(uint32_t *bus_ctx_hdl,
	struct cam_common_bus_wr_port_cfg *port_cfg)
{
	int i, rc = 0;
	struct cam_common_wr_bus_context *ctx = NULL;
	struct cam_common_wr_bus *wr_bus = NULL;
	struct cam_common_wr_bus_res_hw_info *wr_hw_info = NULL;
	struct cam_common_wr_bus_res *res = NULL;
	struct cam_common_bus_pass_cfg *pass_cfg = NULL;
	bool is_match = false;

	if (!bus_ctx_hdl || !port_cfg) {
		CAM_ERR(CAM_UTIL, "NULL input: bus_ctx_hdl=%pK, port_cfg=%pK",
			bus_ctx_hdl, port_cfg);
		return -EINVAL;
	}

	ctx = (struct cam_common_wr_bus_context *)bus_ctx_hdl;
	wr_bus = ctx->bus_hdl;
	res = NULL;
	list_for_each_entry(res, &ctx->res_list, list) {
		if (res->csl_res == port_cfg->res_id) {
			is_match = true;
			break;
		}
	}
	if (!is_match) {
		CAM_ERR(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: Resource ID 0x%x not found in ctx %d",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			port_cfg->res_id, ctx->ctx_id);
		return -ENODEV;
	}

	if (!(port_cfg->hw_ctxt_mask & res->valid_ctx) ||
		!(BIT(port_cfg->pass_index) & res->valid_passes)) {
		pass_cfg = CAM_MEM_ZALLOC(sizeof(*pass_cfg), GFP_KERNEL);
		if (!pass_cfg) {
			CAM_ERR(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: ctx: %d Failed to allocate pass_cfg for res_id 0x%x",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				ctx->ctx_id, port_cfg->res_id);
			return -ENOMEM;
		}
		res->valid_passes |= BIT(port_cfg->pass_index);
		res->valid_ctx |= port_cfg->hw_ctxt_mask;
		pass_cfg->context_pass_id = port_cfg->pass_index |
						(port_cfg->hw_ctxt_mask << 16);
		list_add_tail(&pass_cfg->list, &res->pass_list);
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d Created new pass_cfg (id=0x%x) for res_id 0x%x",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, pass_cfg->context_pass_id, port_cfg->res_id);
	} else {
		pass_cfg = NULL;
		is_match = false;
		list_for_each_entry(pass_cfg, &res->pass_list, list)
			if (pass_cfg->context_pass_id ==
				(port_cfg->pass_index | (port_cfg->hw_ctxt_mask << 16))) {
				is_match = true;
				break;
			}
		if (!is_match) {
			CAM_ERR(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: ctx: %d Pass config missing for res_id 0x%x",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				ctx->ctx_id, port_cfg->res_id);
			return -ENOENT;
		}
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d Reusing existing pass_cfg (id=0x%x)",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, pass_cfg->context_pass_id);
	}
	wr_hw_info = NULL;
	for (i = 0; i < wr_bus->hw_info->num_out_res; i++) {
		if (wr_bus->hw_info->out_hw_info[i].csl_res == port_cfg->res_id) {
			wr_hw_info = &wr_bus->hw_info->out_hw_info[i];
			break;
		}
	}

	for (i = 0; i < port_cfg->num_valid_cfg; i++) {
		if (port_cfg->cfg[i].cfg_type == CAM_COMMON_SYS_CACHE_CFG_TYPE)
			rc = cam_common_wr_bus_syscache_update(bus_ctx_hdl,
				&port_cfg->cfg[i], pass_cfg, wr_hw_info);
		else if (port_cfg->cfg[i].cfg_type == CAM_COMMON_STREAM_CFG_TYPE)
			rc = cam_common_wr_bus_streamcfg_update(bus_ctx_hdl,
				&port_cfg->cfg[i], pass_cfg, wr_hw_info);
		else if (port_cfg->cfg[i].cfg_type == CAM_COMMON_STRIPE_CFG_TYPE)
			rc = cam_common_wr_bus_stripe_update(bus_ctx_hdl,
				&port_cfg->cfg[i], pass_cfg, wr_hw_info);
		else if (port_cfg->cfg[i].cfg_type == CAM_COMMON_UBWC_CFG_TYPE)
			rc = cam_common_wr_bus_ubwc_update(bus_ctx_hdl,
				&port_cfg->cfg[i], pass_cfg, wr_hw_info);
		else
			CAM_ERR(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: ctx: %d cfg %d not supported",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				ctx->ctx_id, port_cfg->cfg[i].cfg_type);

		if (rc < 0) {
			CAM_ERR(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: ctx: %d Update failed (type=%d, idx=%d, rc=%d)",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				ctx->ctx_id, port_cfg->cfg[i].cfg_type, i, rc);
			break;
		}
	}
	return rc;
}

static int cam_common_wr_bus_validate_config(uint32_t *bus_ctx_hdl,
		struct cam_common_wr_bus_config *update)
{
	int ret = 0, i;
	struct cam_common_wr_bus_context *ctx = NULL;
	struct cam_common_bus_wr_port_cfg *port_cfg = NULL;

	if (!bus_ctx_hdl) {
		CAM_ERR(CAM_UTIL, "bus_ctx_hdl is NULL");
		return -EINVAL;
	}

	ctx = (struct cam_common_wr_bus_context *)bus_ctx_hdl;

	if (!update) {
		CAM_ERR(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d update pointer is NULL",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id);
		return -EINVAL;
	}
	if (!update->config_blob) {
		CAM_ERR(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d update->config_blob is NULL",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id);
		return -EINVAL;
	}
	if (update->config_blob->num_ports == 0) {
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: No ports to validate for ctx %d",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id);
		return 0;
	}

	for (i = 0; i < update->config_blob->num_ports; ++i) {
		port_cfg = &update->config_blob->port_cfg[i];
		if (!port_cfg) {
			CAM_ERR(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: ctx: %d Port config is NULL at index %d",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				ctx->ctx_id, i);
			ret = -EINVAL;
			goto exit;
		}

		if (!(ctx->resource_acquired_mask &
			BIT_ULL(port_cfg->res_id % ctx->bus_hdl->hw_info->out_res_base))) {
			CAM_ERR(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: Port %d (res_id %d) not acquired for ctx %d",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				i, port_cfg->res_id, ctx->ctx_id);
			ret = -EINVAL;
			goto exit;
		}

		if (port_cfg->pass_index >= ctx->bus_hdl->hw_info->max_supported_passes) {
			CAM_ERR(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: ctx: %d Invalid pass index %d for res %d (port %d)",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				ctx->ctx_id, port_cfg->pass_index, port_cfg->res_id, i);
			ret = -EINVAL;
			goto exit;
		}
	}
	CAM_DBG(ctx->bus_hdl->hw_info->log_type,
		"%s[%d]: WR bus config validation succeeded for ctx %d",
		ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
		ctx->ctx_id);
exit:
	return ret;
}

int cam_common_wr_bus_config_update(uint32_t *bus_ctx_hdl,
		struct cam_common_wr_bus_config *update)
{
	int rc = 0, i;
	struct cam_common_bus_wr_port_cfg *port_cfg = NULL;
	struct cam_common_wr_bus_context *ctx = NULL;

	if (!bus_ctx_hdl || !update) {
		CAM_ERR(CAM_UTIL, "NULL input pointer(s): bus_ctx_hdl=%pK, update=%pK",
			bus_ctx_hdl, update);
		return -EINVAL;
	}
	ctx = (struct cam_common_wr_bus_context *)bus_ctx_hdl;

	if (!update->config_blob) {
		CAM_ERR(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d Missing configuration blob (update=%pK)",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, update);
		return -EINVAL;
	}

	rc = cam_common_wr_bus_validate_config(bus_ctx_hdl, update);
	if (rc < 0) {
		CAM_ERR(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d Configuration validation failed (rc=%d)",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, rc);
		return rc;
	}
	CAM_DBG(ctx->bus_hdl->hw_info->log_type,
		"%s[%d]: Processing %u ports for ctx: %d",
		ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
		update->config_blob->num_ports, ctx->ctx_id);
	/* Iterate over each port and apply watermark updates */
	for (i = 0; i < update->config_blob->num_ports; ++i) {
		port_cfg = &update->config_blob->port_cfg[i];
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d Updating port %d (res_id=0x%X)",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, i, port_cfg->res_id);

		rc = cam_common_wr_bus_wm_update(bus_ctx_hdl, port_cfg);
		if (rc < 0) {
			CAM_ERR(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: ctx: %d WM update failed for port %d (res_id=0x%X, rc=%d)",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				ctx->ctx_id, i, port_cfg->res_id, rc);
			return rc;
		}
	}
	return 0;
}

int cam_common_wr_bus_get_bl_update(uint32_t *bus_ctx_hdl,
		struct cam_common_wr_bus_bl_update *io_update)
{
	int i, j = 0, num_regval_pairs, size, regval_pair[32] = {0}, rc = 0;
	uint32_t *cmd_buf_addr = NULL;
	uint32_t client_base, iova_addr = 0, img_offset = 0;
	struct cam_common_wr_bus_context *ctx          = NULL;
	struct cam_common_wr_bus *wr_bus       = NULL;
	struct cam_common_wr_bus_res_hw_info *wr_hw_info   = NULL;
	struct cam_cdm_utils_ops *cdm_util_ops = NULL;
	struct cam_common_wr_bus_res *res          = NULL;
	struct cam_common_bus_pass_cfg *pass_cfg     = NULL;
	bool is_match = false;

	if (!bus_ctx_hdl || !io_update) {
		CAM_ERR(CAM_UTIL, "NULL input pointer(s): bus_ctx_hdl=%pK, io_update=%pK",
			bus_ctx_hdl, io_update);
		return -EINVAL;
	}

	ctx = (struct cam_common_wr_bus_context *)bus_ctx_hdl;
	wr_bus = ctx->bus_hdl;
	cdm_util_ops = io_update->cdm_ops;

	if (!(ctx->resource_acquired_mask &
		BIT_ULL(io_update->csl_res % ctx->bus_hdl->hw_info->out_res_base))) {
		CAM_ERR(wr_bus->hw_info->log_type,
			"%s[%d]: ctx: %d CSL resource 0x%x not acquired",
			wr_bus->hw_info->hw_type, wr_bus->hw_idx,
			ctx->ctx_id, io_update->csl_res);
		return -EINVAL;
	}

	for (i = 0; i < wr_bus->hw_info->num_out_res; i++) {
		if (wr_bus->hw_info->out_hw_info[i].csl_res == io_update->csl_res) {
			wr_hw_info = &wr_bus->hw_info->out_hw_info[i];
			break;
		}
	}

	if (!wr_hw_info) {
		CAM_ERR(wr_bus->hw_info->log_type,
			"%s[%d]: ctx: %d HW info for CSL resource 0x%x not found",
			wr_bus->hw_info->hw_type, wr_bus->hw_idx,
			ctx->ctx_id, io_update->csl_res);
		return -EINVAL;
	}

	if (io_update->num_planes > wr_hw_info->max_num_planes) {
		CAM_ERR(wr_bus->hw_info->log_type,
			"%s[%d]: ctx: %d num_planes %d exceeds max %d for CSL resource 0x%x",
			wr_bus->hw_info->hw_type, wr_bus->hw_idx,
			ctx->ctx_id, io_update->num_planes, wr_hw_info->max_num_planes,
			io_update->csl_res);
		return -EINVAL;
	}

	list_for_each_entry(res, &ctx->res_list, list) {
		if (res->csl_res == io_update->csl_res) {
			is_match = true;
			break;
		}
	}
	if (!is_match) {
		CAM_ERR(wr_bus->hw_info->log_type,
			"%s[%d]: ctx: %d Resource entry for res 0x%x not found",
			wr_bus->hw_info->hw_type, wr_bus->hw_idx,
			ctx->ctx_id, io_update->csl_res);
		return -EINVAL;
	}

	is_match = false;
	list_for_each_entry(pass_cfg, &res->pass_list, list) {
		if (pass_cfg->context_pass_id ==
			(io_update->pass_idx | ((io_update->hw_context_id) << 16))) {
			is_match = true;
			break;
		}
	}
	if (!is_match) {
		CAM_ERR(wr_bus->hw_info->log_type,
			"%s[%d]: ctx: %d Pass config not found (pass_idx=%u, hw_ctx_id=%u) for res 0x%x",
			wr_bus->hw_info->hw_type, wr_bus->hw_idx,
			ctx->ctx_id, io_update->pass_idx, io_update->hw_context_id,
			io_update->csl_res);
		return -EINVAL;
	}

	if (!io_update->is_stripe_based && pass_cfg->stripe_cfg.num_stripes > 0) {
		CAM_ERR(wr_bus->hw_info->log_type,
			"%s[%d]: ctx: %d Frame based update requested but resource has %d stripes",
			wr_bus->hw_info->hw_type, wr_bus->hw_idx,
			ctx->ctx_id, pass_cfg->stripe_cfg.num_stripes);
		return -EINVAL;
	}
	if (io_update->is_stripe_based &&
		io_update->stripe_idx >= pass_cfg->stripe_cfg.num_stripes) {
		CAM_ERR(wr_bus->hw_info->log_type,
			"%s[%d]: ctx: %d Requested stripe %d out of range (max %d)",
			wr_bus->hw_info->hw_type, wr_bus->hw_idx,
			ctx->ctx_id, io_update->stripe_idx, pass_cfg->stripe_cfg.num_stripes);
		return -EINVAL;
	}

	io_update->size = 0;
	cmd_buf_addr = io_update->cpu_addr;

	if (pass_cfg->stream_cfg.is_valid) {
		rc = cam_common_wr_bus_update_cdm_buf(pass_cfg->stream_cfg.num_val / 2,
			io_update->remaining_size, pass_cfg->stream_cfg.reg_val_pair,
			cmd_buf_addr, &size, cdm_util_ops, ctx->bus_hdl->hw_info->log_type);
		if (rc) {
			CAM_ERR(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: ctx %d res 0x%x cmd buffer packing failed for stream_cfg",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				ctx->ctx_id, io_update->csl_res);
			return rc;
		}
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx %d res 0x%x cmd buffer packed for stream_cfg num_regval_pair %d",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, io_update->csl_res, pass_cfg->stream_cfg.num_val / 2);
		cmd_buf_addr += size;
		io_update->size += size * 4;
		io_update->remaining_size -= (size*4);
		cam_common_wr_bus_try_dump_pairs(io_update->dump_addr,
			io_update->remaining_dump_size, pass_cfg->stream_cfg.reg_val_pair,
			pass_cfg->stream_cfg.num_val, ctx->bus_hdl->hw_info->log_type,
			ctx->ctx_id);
	}

	if (pass_cfg->sys_cache_info.is_valid) {
		rc = cam_common_wr_bus_update_cdm_buf(pass_cfg->sys_cache_info.num_val / 2,
			io_update->remaining_size, pass_cfg->sys_cache_info.reg_val_pair,
			cmd_buf_addr, &size, cdm_util_ops, ctx->bus_hdl->hw_info->log_type);
		if (rc) {
			CAM_ERR(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: ctx %d res 0x%x cmd buffer packing failed for syscache_cfg",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				ctx->ctx_id, io_update->csl_res);
			return rc;
		}
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx %d res 0x%x cmd buffer packed for syscache_cfg num_regval_pair %d",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, io_update->csl_res, pass_cfg->sys_cache_info.num_val / 2);
		cmd_buf_addr += size;
		io_update->size += size * 4;
		io_update->remaining_size -= (size*4);
		cam_common_wr_bus_try_dump_pairs(io_update->dump_addr,
			io_update->remaining_dump_size, pass_cfg->sys_cache_info.reg_val_pair,
			pass_cfg->sys_cache_info.num_val, ctx->bus_hdl->hw_info->log_type,
			ctx->ctx_id);
	}

	if (pass_cfg->ubwc_cfg.is_valid) {
		rc = cam_common_wr_bus_update_cdm_buf(pass_cfg->ubwc_cfg.num_val / 2,
			io_update->remaining_size, pass_cfg->ubwc_cfg.reg_val_pair,
			cmd_buf_addr, &size, cdm_util_ops, ctx->bus_hdl->hw_info->log_type);
		if (rc) {
			CAM_ERR(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: ctx %d res 0x%x cmd buffer packing failed for ubwc_cfg",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				ctx->ctx_id, io_update->csl_res);
			return rc;
		}
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx %d res 0x%x cmd buffer packed for ubwc_cfg num_regval_pair %d",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, io_update->csl_res, pass_cfg->ubwc_cfg.num_val / 2);

		cmd_buf_addr += size;
		io_update->size += size * 4;
		io_update->remaining_size -= (size*4);
		cam_common_wr_bus_try_dump_pairs(io_update->dump_addr,
			io_update->remaining_dump_size, pass_cfg->ubwc_cfg.reg_val_pair,
			pass_cfg->ubwc_cfg.num_val, ctx->bus_hdl->hw_info->log_type,
			ctx->ctx_id);
	}

	if (io_update->is_stripe_based) {
		rc = cam_common_wr_bus_update_cdm_buf(
			pass_cfg->stripe_cfg.stripe_info[io_update->stripe_idx]->num_val / 2,
			io_update->remaining_size,
			pass_cfg->stripe_cfg.stripe_info[io_update->stripe_idx]->reg_val_pair,
			cmd_buf_addr, &size, cdm_util_ops, ctx->bus_hdl->hw_info->log_type);
		if (rc) {
			CAM_ERR(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: ctx %d res 0x%x stripe_idx %d cmdbuff pack failed for stripe_cfg",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				ctx->ctx_id, io_update->csl_res, io_update->stripe_idx);
			return rc;
		}
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx %d res 0x%x stripe_idx %d cmdbuff packed for stripe_cfg num_regval_pair %d",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, io_update->csl_res, io_update->stripe_idx,
			pass_cfg->stripe_cfg.stripe_info[io_update->stripe_idx]->num_val / 2);
		cmd_buf_addr += size;
		io_update->size += size * 4;
		io_update->remaining_size -= (size*4);
		cam_common_wr_bus_try_dump_pairs(io_update->dump_addr,
			io_update->remaining_dump_size,
			pass_cfg->stripe_cfg.stripe_info[io_update->stripe_idx]->reg_val_pair,
			pass_cfg->stripe_cfg.stripe_info[io_update->stripe_idx]->num_val,
			ctx->bus_hdl->hw_info->log_type, ctx->ctx_id);
	}

	for (i = 0; i < io_update->num_planes; i++) {
		client_base = ctx->bus_hdl->client_base[wr_hw_info->wm_idx[i]];
		if (io_update->plane_io[i].valid_addr_mask & BIT(CAM_COMMON_WR_BUS_IMAGE_ADDR)) {
			img_offset = CAM_36BIT_INTF_GET_IOVA_OFFSET(
				io_update->plane_io[i].image_addr);
			iova_addr = CAM_36BIT_INTF_GET_IOVA_BASE(io_update->plane_io[i].image_addr);
			regval_pair[j++] = client_base +
				wr_bus->hw_info->bus_client_reg->image_addr;
			regval_pair[j++] = iova_addr;
			regval_pair[j++] = client_base +
				wr_bus->hw_info->bus_client_reg->addr_cfg;
			regval_pair[j++] = img_offset;
			CAM_DBG(wr_bus->hw_info->log_type,
				"%s[%d]: ctx: %d Res: %u plane: %d added image_addr: 0x%x offset: 0x%x",
				wr_bus->hw_info->hw_type, wr_bus->hw_idx,
				ctx->ctx_id, io_update->csl_res, i, iova_addr, img_offset);
		}
		if (io_update->plane_io[i].valid_addr_mask &
			BIT(CAM_COMMON_WR_BUS_UBWC_META_ADDR)) {
			iova_addr = CAM_36BIT_INTF_GET_IOVA_BASE(
				io_update->plane_io[i].ubwc_meta_addr);
			regval_pair[j++] = client_base +
				wr_bus->hw_info->bus_client_reg->ubwc_meta_addr;
			regval_pair[j++] = iova_addr;
			CAM_DBG(wr_bus->hw_info->log_type,
				"%s[%d]: ctx: %d Res: %u plane: %d added ubwc_meta_addr 0x%x",
				wr_bus->hw_info->hw_type, wr_bus->hw_idx,
				ctx->ctx_id, io_update->csl_res, i, iova_addr);
		}
	}
	num_regval_pairs = j / 2;

	if (num_regval_pairs) {
		rc = cam_common_wr_bus_update_cdm_buf(num_regval_pairs,
			io_update->remaining_size, regval_pair,
			cmd_buf_addr, &size, cdm_util_ops, ctx->bus_hdl->hw_info->log_type);
		if (rc) {
			CAM_ERR(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: ctx %d res 0x%x cmd buffer packing failed for addresses",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				ctx->ctx_id, io_update->csl_res);
			return rc;
		}
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx %d res 0x%x cmd buffer packed for addresses num_regval_pair %d",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, io_update->csl_res, num_regval_pairs);
		cmd_buf_addr += size;
		io_update->size += size * 4;
		io_update->remaining_size -= (size*4);
		cam_common_wr_bus_try_dump_pairs(io_update->dump_addr,
			io_update->remaining_dump_size, regval_pair,
			(size_t)j, ctx->bus_hdl->hw_info->log_type,
			ctx->ctx_id);
	}
	return 0;
}

int cam_common_wr_bus_release(uint32_t *bus_ctx_hdl, uint32_t csl_res)
{
	int rc = 0;
	int i;
	struct cam_common_wr_bus_context *ctx = NULL;
	struct cam_common_wr_bus_res  *res = NULL;
	struct cam_common_bus_pass_cfg *pass_cfg = NULL, *tpass_cfg = NULL;

	if (!bus_ctx_hdl) {
		CAM_ERR(CAM_UTIL, "NULL bus_ctx_hdl pointer");
		return -EINVAL;
	}
	ctx = (struct cam_common_wr_bus_context *)bus_ctx_hdl;

	if (!(ctx->resource_acquired_mask &
		BIT_ULL(csl_res % ctx->bus_hdl->hw_info->out_res_base))) {
		CAM_ERR(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d Attempt to release unacquired resource %u",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, csl_res);
		return -EINVAL;
	}

	list_for_each_entry(res, &ctx->res_list, list) {
		if (res->csl_res == csl_res)
			break;
	}

	list_for_each_entry_safe(pass_cfg, tpass_cfg,
			 &res->pass_list, list) {
		for (i = 0; i < CAM_COMMON_BUS_MAX_STRIPES; i++) {
			if (!pass_cfg->stripe_cfg.stripe_info[i])
				break;
			CAM_MEM_FREE(pass_cfg->stripe_cfg.stripe_info[i]);
			CAM_DBG(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: ctx: %d Freed stripe %d for pass_cfg %pK (resource %u)",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				ctx->ctx_id, i, pass_cfg, csl_res);
		}
		list_del_init(&pass_cfg->list);
		CAM_MEM_FREE(pass_cfg);
		CAM_DBG(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: ctx: %d Freed pass_cfg %pK for resource %u",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			ctx->ctx_id, pass_cfg, csl_res);
	}
	list_del_init(&res->list);
	CAM_MEM_FREE(res);
	if (!ctx->bus_hdl->hw_info->is_res_sharing)
		ctx->bus_hdl->resource_acquired_mask &=
			~BIT_ULL(csl_res % ctx->bus_hdl->hw_info->out_res_base);
	ctx->resource_acquired_mask &= ~BIT_ULL(csl_res % ctx->bus_hdl->hw_info->out_res_base);
	CAM_DBG(ctx->bus_hdl->hw_info->log_type,
		"%s[%d]: ctx: %d Released resource 0x%x, cleared bit %u, new mask 0x%X",
		ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
		ctx->ctx_id, csl_res, csl_res % ctx->bus_hdl->hw_info->out_res_base,
		ctx->resource_acquired_mask);

	return rc;
}

int cam_common_wr_bus_top_release(uint32_t *bus_ctx_hdl)
{
	int rc = 0;
	struct cam_common_wr_bus_context *ctx = NULL;
	struct cam_common_wr_bus_res *res = NULL, *tres = NULL;

	if (!bus_ctx_hdl) {
		CAM_ERR(CAM_UTIL, "NULL bus_ctx_hdl supplied");
		return -EINVAL;
	}

	ctx = (struct cam_common_wr_bus_context *)bus_ctx_hdl;
	CAM_DBG(ctx->bus_hdl->hw_info->log_type,
		"%s[%d]: Releasing WR bus resources for ctx_id=%d",
		ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
		ctx->ctx_id);
	/* Walk the resource list safely, releasing each entry */
	list_for_each_entry_safe(res, tres, &ctx->res_list, list) {
		CAM_WARN(ctx->bus_hdl->hw_info->log_type,
			"%s[%d]: Resource 0x%x not released for ctx_id=%d, attempting release",
			ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
			res->csl_res, ctx->ctx_id);

		rc = cam_common_wr_bus_release(bus_ctx_hdl, res->csl_res);
		if (rc < 0) {
			CAM_ERR(ctx->bus_hdl->hw_info->log_type,
				"%s[%d]: Failed to release resource 0x%x for ctx_id=%d, rc=%d",
				ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
				res->csl_res, ctx->ctx_id, rc);
		}
	}

	list_del_init(&ctx->list);
	CAM_DBG(ctx->bus_hdl->hw_info->log_type,
		"%s[%d]: WR bus context freed for ctx_id=%d",
		ctx->bus_hdl->hw_info->hw_type, ctx->bus_hdl->hw_idx,
		ctx->ctx_id);
	CAM_MEM_FREE(ctx);

	return rc;
}

int cam_common_wr_bus_deinit(uint32_t *bus_hdl)
{
	int rc = 0;
	struct cam_common_wr_bus *wr_bus = NULL;
	struct cam_common_wr_bus_context *ctx = NULL, *tctx = NULL;

	if (!bus_hdl) {
		CAM_ERR(CAM_UTIL, "NULL bus handle supplied");
		return -EINVAL;
	}

	wr_bus = (struct cam_common_wr_bus *)bus_hdl;

	list_for_each_entry_safe(ctx, tctx, &wr_bus->ctx_list, list) {
		int ctx_rc;

		CAM_WARN(wr_bus->hw_info->log_type,
			"%s[%d]: Context %d not released before bus deinit, forcing release",
			wr_bus->hw_info->hw_type, wr_bus->hw_idx,
			ctx->ctx_id);
		ctx_rc = cam_common_wr_bus_top_release((uint32_t *)ctx);
		if (ctx_rc) {
			CAM_ERR(wr_bus->hw_info->log_type,
				"%s[%d]: Failed to release context %d rc=%d",
				wr_bus->hw_info->hw_type, wr_bus->hw_idx,
				ctx->ctx_id, ctx_rc);
			rc = ctx_rc;
		}
	}

	CAM_DBG(wr_bus->hw_info->log_type, "%s[%d]: Freeing WR bus object %pK",
		wr_bus->hw_info->hw_type, wr_bus->hw_idx, wr_bus);
	CAM_MEM_FREE(wr_bus);

	return rc;
}

int cam_common_wr_bus_get_res_for_mid(
	struct cam_common_wr_bus_hw_info *hw_info,
	uint32_t mid, uint32_t *out_res_id)
{
	int i, plane, j;
	uint32_t client_idx;

	if (!hw_info || !out_res_id)
		return -EINVAL;

	for (i = 0; i < hw_info->num_out_res; i++) {
		for (plane = 0; plane < hw_info->out_hw_info[i].max_num_planes; plane++) {
			client_idx = hw_info->out_hw_info[i].wm_idx[plane];
			for (j = 0; j < hw_info->client_caps[client_idx].num_mid; j++) {
				if (hw_info->client_caps[client_idx].mid[j] == mid) {
					*out_res_id = hw_info->out_hw_info[i].csl_res;
					return 0;
				}
			}
		}
	}

	return -ENOENT;
}
