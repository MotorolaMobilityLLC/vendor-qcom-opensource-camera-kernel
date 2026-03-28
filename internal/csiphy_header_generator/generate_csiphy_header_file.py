#!/usr/bin/env python
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.

import datetime
import re
import pandas as pd
from collections import OrderedDict

'''
python version should be 3.xxx and install pandas package

We should put below files in the same folder with a required_parameters.csv
  - SW_Delivery_CPHY_datarate_settings_short_channel.csv
  - SW_Delivery_CPHY_Mission_Mode.csv
  - SW_Delivery_DPHY_DPHY_combo_Mode.csv
  - SW_Delivery_DPHY_Mission_Mode.csv

required_parameters.csv format:
VERSION,YEAR,DATARATE,CPHY,DPHY,COMBO
250,2025,SW_Delivery_CPHY_datarate_settings_std_channel.csv,SW_Delivery_CPHY_Mission_Mode.csv,SW_Delivery_DPHY_Mission_Mode.csv,SW_Delivery_DPHY_DPHY_combo_Mode.csv

Usage
python generate_csiphy_header_file.py
'''

CTRL_PATTERN = re.compile(r'((?:2PHASE|3PHASE|COMMON)_CTRL\d*)(\[.*\])', re.IGNORECASE)

def extract_regname(regname: str) -> str | None:
    if not isinstance(regname, str):
        return None
    m = CTRL_PATTERN.search(regname)
    return m.group(1).upper() if m else None


def load_parameters(path: str) -> pd.DataFrame:
    df = pd.read_csv(path, encoding="utf-8-sig")
    # Normalize headers: uppercase + strip + remove BOM
    df.columns = [c.strip().upper().replace('\uFEFF', '') for c in df.columns]
    return df


def get_col(df: pd.DataFrame, name: str, aliases=None) -> str:
    """Return the actual column name in df that matches name or any alias."""
    aliases = (aliases or []) + [name]
    normalized = [a.strip().upper() for a in aliases]
    cols = [c.strip().upper() for c in df.columns]
    for candidate in normalized:
        if candidate in cols:
            return candidate
    raise KeyError(f"Missing required column '{name}' (tried aliases: {normalized}). "
                   f"Found columns: {df.columns.tolist()}")

parameters = load_parameters("required_parameters.csv")
if parameters.empty or len(parameters) == 0:
    raise ValueError("required_parameters.csv is empty or invalid")
version = int(parameters.iloc[0][get_col(parameters, "VERSION")])
start_year = str(parameters.iloc[0][get_col(parameters, "YEAR")])
_datarate = str(parameters.iloc[0][get_col(parameters, "DATARATE")])
dphy = str(parameters.iloc[0][get_col(parameters, "DPHY")])
cphy = str(parameters.iloc[0][get_col(parameters, "CPHY")])
combo = str(parameters.iloc[0][get_col(parameters, "COMBO")])

a = int(version / 100)
b = int(version % 100 / 10)
c = int(version % 10)

now = datetime.datetime.now()

try:
    datarate = pd.read_csv(_datarate, usecols=[';COMMAND', 'ADDRESS', 'DATA', 'CORE', 'SEQUENCENAME', 'REGNAME'])
except FileNotFoundError:
    raise FileNotFoundError(f"Datarate CSV file not found: {_datarate}")
except pd.errors.EmptyDataError:
    raise ValueError(f"Datarate CSV file is empty: {_datarate}")
except KeyError as e:
    raise KeyError(f"Missing required column in {_datarate}: {e}")

line_number = []
line_number2 = []
line_name = []

for i in range(datarate.shape[0]):
    if datarate[';COMMAND'][i].find(';func_datarate_dependent_cphy_mission_mode(accInstAddress') != -1:
        line_name.append(datarate["DATA"][i])

    if datarate[';COMMAND'][i].find(";cphy_afe(accInstAddress") != -1 or datarate[';COMMAND'][i] == ';Returning from cphy_afe':
        line_number.append(i)

    if datarate[';COMMAND'][i].find(";cphy_datarate_dependent(accInstAddress") != -1 or \
       datarate[';COMMAND'][i] == ';Returning from cphy_datarate_dependent':
        line_number2.append(i)

dphydata = pd.read_csv(dphy, usecols=[';COMMAND', 'ADDRESS', 'DATA', 'CORE', 'SEQUENCENAME', 'REGNAME'])
dphyline_number = []
dphyline_number_rst_enter = []
dphyline_number_common = []
dphyline_number_irq = []
dphyline_number_rst_exit = []
for i in range(dphydata.shape[0]):
    if dphydata[';COMMAND'][i][:11] == ';csi_2phase' or dphydata[';COMMAND'][i][:26] == ';Returning from csi_2phase':
        dphyline_number.append(i)

    if dphydata[';COMMAND'][i][:17] == ';phy_sw_reset_set' or dphydata[';COMMAND'][i][:32] == ';Returning from phy_sw_reset_set':
        dphyline_number_rst_enter.append(i)

    if dphydata[';COMMAND'][i][:19] == ';mask_irq_registers' or dphydata[';COMMAND'][i][:34] == ';Returning from mask_irq_registers':
        dphyline_number_irq.append(i)

    # dphy common register
    if dphydata[';COMMAND'][i][:17] == ';cmn_current_gain' or dphydata[';COMMAND'][i][:32] == ';Returning from cmn_current_gain':
        dphyline_number_common.append(i)
    if dphydata[';COMMAND'][i][:18] == ';powerup_lanes_2ph' or dphydata[';COMMAND'][i][:33] == ';Returning from powerup_lanes_2ph':
        dphyline_number_common.append(i)
    if dphydata[';COMMAND'][i][:15] == ';enable_cal_clk' or dphydata[';COMMAND'][i][:30] == ';Returning from enable_cal_clk':
        dphyline_number_common.append(i)

    if dphydata[';COMMAND'][i][:18] == ';output_bus_select' or dphydata[';COMMAND'][i][:47] == ';Returning from func_power_up_dphy_mission_mode':
        dphyline_number_rst_exit.append(i)

cphydata = pd.read_csv(cphy, usecols=[';COMMAND', 'ADDRESS', 'DATA', 'CORE', 'SEQUENCENAME', 'REGNAME'])
cphyline_number = []
cphyline_number_common = []
cphyline_number_rst_exit = []
for i in range(cphydata.shape[0]):
    if cphydata[';COMMAND'][i][:11] == ';csi_3phase' or cphydata[';COMMAND'][i][:26] == ';Returning from csi_3phase':
        cphyline_number.append(i)

    # cphy common register
    if cphydata[';COMMAND'][i][:17] == ';cmn_current_gain' or cphydata[';COMMAND'][i][:32] == ';Returning from cmn_current_gain':
        cphyline_number_common.append(i)
    if cphydata[';COMMAND'][i][:18] == ';powerup_lanes_3ph' or cphydata[';COMMAND'][i][:33] == ';Returning from powerup_lanes_3ph':
        cphyline_number_common.append(i)
    if cphydata[';COMMAND'][i][:15] == ';enable_cal_clk' or cphydata[';COMMAND'][i][:30] == ';Returning from enable_cal_clk':
        cphyline_number_common.append(i)

    if cphydata[';COMMAND'][i][:18] == ';output_bus_select' or cphydata[';COMMAND'][i][:33] == ';Returning from output_bus_select':
        cphyline_number_rst_exit.append(i)

combodata = pd.read_csv(combo, usecols=[';COMMAND', 'ADDRESS', 'DATA', 'CORE', 'SEQUENCENAME', 'REGNAME'])
comboline_number_rst_exit = []
for i in range(combodata.shape[0]):
    if combodata[';COMMAND'][i][:18] == ';output_bus_select' or combodata[';COMMAND'][i][:33] == ';Returning from output_bus_select':
        comboline_number_rst_exit.append(i)

str_g = "General Public License"
str_g2 = ''.join(re.findall(r'\b\w', str_g))

file_path = f"cam_csiphy_{a}_{b}_{c}_hwreg.h"
with open(file_path, "w") as file:
    file.write(f"/* SPDX-License-Identifier: {str_g2}-2.0-only */\n")
    file.write(f"/*\n * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.\n */\n\n")

    file.write(f"#ifndef _CAM_CSIPHY_{a}_{b}_{c}_HWREG_H_\n"
               f"#define _CAM_CSIPHY_{a}_{b}_{c}_HWREG_H_\n\n"
               f'#include "../cam_csiphy_dev.h\"\n\n'
               f"struct cam_csiphy_aon_sel_params_t aon_cam_select_params_{a}_{b}_{c} = {{\n"
               f"\t.aon_cam_sel_offset[0] = 0x01E0,\n"
               f"\t.aon_cam_sel_offset[1] = 0x01E4,\n"
               f"\t.cam_sel_mask = BIT(0),\n"
               f"\t.mclk_sel_mask = BIT(8),\n"
               f"}};\n\n")

    file.write(f'struct cam_cphy_dphy_status_reg_params_t status_regs_{a}_{b}_{c} = {{\n'
               f"\t.csiphy_3ph_status0_offset = 0x0340,\n"
               f"\t.csiphy_2ph_status0_offset = 0x00C0,\n"
               f"\t.refgen_status_offset = 0x1184,\n"
               f"\t.cphy_lane_status = {{0x0358, 0x0758, 0x0B58}},\n"
               f"\t.csiphy_3ph_status_size = 24,\n"
               f"\t.csiphy_2ph_status_size = 20,\n"
               f"}};\n\n")

    seen = set()
    def emit(addr, data, delay, macro, use_seen, comment = None):
        if use_seen:
            key = (addr, data, delay, macro)
            if key in seen:
                return
            seen.add(key)
        suffix = f"  // {comment}" if comment else ""
        file.write(f'\t{{0x{addr}, 0x{data}, 0x{delay:02X}, {macro}}},{suffix}\n')


    file.write(f'struct csiphy_reg_t csiphy_lane_en_reg_{a}_{b}_{c}[] = {{\n'
               f"\t{{0x1014, 0x00, 0x00, CSIPHY_LANE_ENABLE}},  // COMMON_CTRL5\n"
               f"}};\n\n")


    # NOTE: COMMON: cphy and dphy common registers
    seen.clear()
    def collect_common_regs(data, line_number_common, common_set, order):
        for i, start_line in enumerate(line_number_common[:-1]):
            end_line = line_number_common[i + 1]

            for j in range(start_line, end_line):
                if data[";COMMAND"][j] != "REG_WRITE":
                    continue

                delay = "00"
                if (j + 1) < len(data[";COMMAND"]) and data[";COMMAND"][j + 1] == "DELAY_US":
                    delay = data["DATA"][j + 1][2:]
                delay = int(delay)

                addr = str(data["ADDRESS"][j][-4:])
                # WARN: addr 0x1014 is lane enable register, managed by driver
                if addr == "1014":
                    continue

                reg_data = str(data["DATA"][j][-2:])
                comment = extract_regname(str(data["REGNAME"][j]))

                if comment[:6] != "COMMON":
                    break

                key = (addr, reg_data, delay, comment)

                if key in seen:
                    continue
                seen.add(key)
                common_set.add(key)

                group_key = (addr, comment)
                if group_key not in order:
                    order.append(group_key)


    order = []
    dphy_common_set = set()
    cphy_common_set = set()

    seen.clear()
    collect_common_regs(dphydata, dphyline_number_common, dphy_common_set, order)

    seen.clear()
    collect_common_regs(cphydata, cphyline_number_common, cphy_common_set, order)

    # Collect common set and unique set for cphy and dphy
    common_set = dphy_common_set.intersection(cphy_common_set)
    dphy_unique_set = dphy_common_set - common_set
    cphy_unique_set = cphy_common_set - common_set

    # 'groups' is used to collect the different assigned values in one register
    groups = OrderedDict((gk, []) for gk in order)
    def add_to_group(key):
        gk = (key[0], key[3])  # (addr, comment)
        if gk not in groups:
            groups[gk] = []
        groups[gk].append(key)

    for k in common_set:
        add_to_group(k)
    for k in dphy_unique_set:
        add_to_group(k)
    for k in cphy_unique_set:
        add_to_group(k)

    # rank order: DEFAULT, 2PH, 3PH
    def entry_rank(k):
        if k in common_set:
            return 0 # default common set
        if k in dphy_unique_set:
            return 1 # dphy_unique_set
        return 2     # cphy_unique_set

    file.write(f"struct csiphy_reg_t csiphy_common_reg_{a}_{b}_{c}[] = {{\n")
    for (addr, comment), entries in groups.items():
        entries.sort(key=entry_rank)
        for (addr, reg_data, delay, comment) in entries:

            if (addr, reg_data, delay, comment) in dphy_unique_set:
                macro = "CSIPHY_2PH_REGS"
            elif (addr, reg_data, delay, comment) in cphy_unique_set:
                macro = "CSIPHY_3PH_REGS"
            else:
                macro = "CSIPHY_DEFAULT_PARAMS"

            emit(addr, reg_data, delay, macro, True, comment=comment)
    file.write("};\n\n")


    # NOTE: COMMON: reset enter
    seen.clear()
    file.write(f'struct csiphy_reg_t csiphy_reset_enter_reg_{a}_{b}_{c}[] = {{\n')
    for i, start_line in enumerate(dphyline_number_rst_enter[:-1]):
        end_line = dphyline_number_rst_enter[i + 1]

        for j in range(start_line, end_line):
            if dphydata[";COMMAND"][j] != "REG_WRITE":
                continue

            delay = "00"
            if (j + 1) < len(dphydata[";COMMAND"]) and dphydata[";COMMAND"][j + 1] == "DELAY_NS":
                delay = dphydata["DATA"][j + 1][2:]

            delay = int(delay)
            addr = str(dphydata['ADDRESS'][j][-4:])
            data = str(dphydata['DATA'][j][-2:])
            macro = "CSIPHY_DEFAULT_PARAMS"
            comment = extract_regname(str(dphydata['REGNAME'][j]))

            emit(addr, data, delay, macro, True, comment = comment)
    file.write(f"}};\n\n")


    # NOTE: COMMON: reset exit
    seen.clear()
    rst_exit_regs = []
    file.write(f'struct csiphy_reg_t csiphy_reset_exit_reg_{a}_{b}_{c}[] = {{\n')
    # dphy
    for i, start_line in enumerate(dphyline_number_rst_exit[:-1]):
        end_line = dphyline_number_rst_exit[i + 1]

        for j in range(start_line, end_line):
            if dphydata[";COMMAND"][j] != "REG_WRITE":
                continue

            delay = "00"
            # NOTE: This DELAY_US is acquired at the end of the power up procedure
            if (j + 2) < len(dphydata[";COMMAND"]) and dphydata[";COMMAND"][j + 2] == "DELAY_US":
                delay = dphydata["DATA"][j + 2][2:]

            delay = int(delay)
            addr = str(dphydata['ADDRESS'][j][-4:])
            data = str(dphydata['DATA'][j][-2:])
            macro = "CSIPHY_2PH_REGS"
            comment = extract_regname(str(dphydata['REGNAME'][j]))

            key = (addr, data, delay)
            if key in seen:
                continue
            seen.add(key)
            rst_exit_regs.append((addr, data, delay, macro, comment))

    # combo
    for i, start_line in enumerate(comboline_number_rst_exit[:-1]):
        end_line = comboline_number_rst_exit[i + 1]

        for j in range(start_line, end_line):
            if combodata[";COMMAND"][j] != "REG_WRITE":
                continue

            delay = "00"
            # NOTE: This DELAY_US is acquired at the end of the power up procedure
            if (j + 2) < len(combodata[";COMMAND"]) and combodata[";COMMAND"][j + 2] == "DELAY_US":
                delay = combodata["DATA"][j + 2][2:]

            delay = int(delay)
            addr = str(combodata['ADDRESS'][j][-4:])
            data = str(combodata['DATA'][j][-2:])
            macro = "CSIPHY_2PH_COMBO_REGS"
            comment = extract_regname(str(combodata['REGNAME'][j]))

            key = (addr, data, delay)
            if key in seen:
                continue
            seen.add(key)
            rst_exit_regs.append((addr, data, delay, macro, comment))

    # cphy
    for i, start_line in enumerate(cphyline_number_rst_exit[:-1]):
        end_line = cphyline_number_rst_exit[i + 1]

        for j in range(start_line, end_line):
            if cphydata[";COMMAND"][j] != "REG_WRITE":
                continue

            delay = "00"
            # NOTE: This DELAY_US is acquired at the end of the power up procedure
            if (j + 2) < len(cphydata[";COMMAND"]) and cphydata[";COMMAND"][j + 2] == "DELAY_US":
                delay = cphydata["DATA"][j + 2][2:]

            delay = int(delay)
            addr = str(cphydata['ADDRESS'][j][-4:])
            data = str(cphydata['DATA'][j][-2:])
            macro = "CSIPHY_3PH_REGS"
            comment = extract_regname(str(cphydata['REGNAME'][j]))

            key = (addr, data, delay)
            if key in seen:
                continue
            seen.add(key)
            rst_exit_regs.append((addr, data, delay, macro, comment))

    for (addr, data, delay, macro, comment) in rst_exit_regs:
        emit(addr, data, delay, macro, True, comment)
    file.write(f"}};\n\n")


    # NOTE: COMMON: mask irq (obtained directly from dphy)
    seen.clear()
    file.write(f'struct csiphy_reg_t csiphy_irq_reg_{a}_{b}_{c}[] = {{\n')
    for i, start_line in enumerate(dphyline_number_irq[:-1]):
        end_line = dphyline_number_irq[i + 1]

        for j in range(start_line, end_line):
            if dphydata[";COMMAND"][j] != "REG_WRITE":
                continue

            delay = int("00")
            addr = str(dphydata['ADDRESS'][j][-4:])
            data = str(dphydata['DATA'][j][-2:])
            macro = "CSIPHY_DEFAULT_PARAMS"
            comment = extract_regname(str(dphydata['REGNAME'][j]))

            emit(addr, data, delay, macro, False, comment = comment)
    file.write(f"}};\n\n")


    # NOTE: DPHY mission
    seen.clear()
    clk_ln_regs = []
    file.write(f'struct csiphy_reg_t csiphy_2ph_v{a}_{b}_{c}_reg[] = {{\n')
    for i, start_line in enumerate(dphyline_number[:-1]):
        end_line = dphyline_number[i + 1]
        dphy_group = dphydata[";COMMAND"][start_line]

        init_offset_found = ("init" in dphy_group) or "offset_cal" in (dphy_group)
        skew_found = ("deskewcal" in dphy_group)

        for j in range(start_line, end_line):
            if dphydata[";COMMAND"][j] != "REG_WRITE":
                continue

            delay = "00"
            if (j + 1) < len(dphydata[";COMMAND"]) and dphydata[";COMMAND"][j + 1] == "DELAY_US":
                delay = dphydata["DATA"][j + 1][2:]

            delay = int(delay)
            addr = str(dphydata['ADDRESS'][j][-4:])
            data = str(dphydata['DATA'][j][-2:])
            macro = "CSIPHY_DEFAULT_PARAMS"
            comment = extract_regname(str(dphydata['REGNAME'][j]))

            # WARN: collect clock parameters, we deal with "0x28" individually
            if addr == "0E00" or addr == "0E0C" or addr == "0E38":
                clk_ln_regs.append(("00" + addr[2:], data, delay, macro, comment))
                continue
            if addr == "0E28":
                macro = "CSIPHY_2PH_SEC_CLK_LN_SETTINGS"
                clk_ln_regs.append(("00" + addr[2:], data, delay, macro, comment))
                continue

            # WARN: The special case is used to keep the register in order
            if addr == "0E30":
                addr = "0030"

            # We only keep the register start with "00" prefix
            if addr[:2] != "00":
                continue

            if init_offset_found:
                if addr.endswith("08"):
                    macro = "CSIPHY_SETTLE_CNT_LOWER_BYTE"
                if addr.endswith("28"):
                    macro = "CSIPHY_2PH_SEC_CLK_LN_SETTINGS"
            if skew_found:
                    macro = "CSIPHY_SKEW_CAL"

            emit(addr, data, delay, macro, True, comment)
    file.write(f"}};\n\n")

    file.write(f'struct csiphy_reg_t csiphy_2ph_v{a}_{b}_{c}_clk_ln_reg[] = {{\n')
    for (addr, data, delay, macro, comment) in clk_ln_regs:
        emit(addr, data, delay, macro, True, comment)
    file.write(f"}};\n\n")


    # NOTE: CPHY Mission
    seen.clear()
    print_empty_line = True
    file.write(f'struct csiphy_reg_t csiphy_3ph_v{a}_{b}_{c}_reg[] = {{\n')
    for i, line_start in enumerate(cphyline_number[:-1]):
        line_end = cphyline_number[i + 1]
        if cphydata[';COMMAND'][line_start][:11] == ';csi_3phase':
            for j in range(line_start, line_end):
                if cphydata[";COMMAND"][j] == "REG_WRITE":
                    delay = "00"
                    if (j + 1) < len(cphydata[";COMMAND"]) and cphydata[";COMMAND"][j + 1] == "DELAY_US":
                        delay = cphydata["DATA"][j + 1][2:]

                    addr_prefix = "00"
                    addr_suffix = str(cphydata['ADDRESS'][j][-2:]).upper()
                    if addr_suffix == "10":
                        addr_prefix = "01"

                    comment = extract_regname(str(cphydata['REGNAME'][j]))

                    if len(seen) == 5 and print_empty_line:
                        print_empty_line = False
                        file.write(f"\n")

                    delay = int(delay)
                    addr = addr_prefix + addr_suffix
                    data = str(cphydata['DATA'][j][-2:]).upper()
                    macro = "CSIPHY_DEFAULT_PARAMS"
                    emit(addr, data, delay, macro, True, comment)
    file.write(f"}};\n\n")


    # NOTE: DataRate
    def write_datarate_header(file, version, rate):
        if rate < 1000:
            suffix = "Msps"
            file.write(f"struct csiphy_reg_t datarate_{version}_{rate}{suffix}[] = {{\n")
        else:
            val = float(rate) / 1000.0
            datarate_a = str(val)[0]
            datarate_b = str(val)[2:]
            file.write(f"struct csiphy_reg_t datarate_{version}_{datarate_a}p{datarate_b}Gsps[] = {{\n")


    def write_block(datarate, ranges, rate):
        for begin, end in ranges:
            for i in range(begin, end):
                if datarate[";COMMAND"][i] != "REG_WRITE":
                    continue
                delay = int("00")
                addr_suffix = str(datarate['ADDRESS'][i][-2:])
                data = str(datarate['DATA'][i][-2:])

                if addr_suffix == "78":
                    macro = "CSIPHY_CDR_LN_SETTINGS"
                elif addr_suffix == "0C":
                    macro = "CSIPHY_SETTLE_CNT_LOWER_BYTE"
                elif addr_suffix == "08":
                    macro = "CSIPHY_SETTLE_CNT_HIGHER_BYTE"
                else:
                    macro = "CSIPHY_DEFAULT_PARAMS"

                comment = extract_regname(str(datarate['REGNAME'][i]))

                emit("00" + addr_suffix, data, delay, macro, True, comment)


    def write_one_rate(file, version, i, rate, line_number, line_number2, datarate):
        seen.clear()

        write_datarate_header(file, version, rate)

        file.write("\t/* AFE Settings */\n")
        afe_ranges = []
        for n in range(3):
            begin = line_number[6 * i + 2 * n]
            end = line_number[6 * i + 2 * n + 1]
            afe_ranges.append((begin, end))
        write_block(datarate, afe_ranges, rate)

        file.write("\t/* Datarate Sensitive */\n")
        sensitive_ranges = []
        for n in range(3):
            begin = line_number2[6 * i + 2 * n]
            end = line_number2[6 * i + 2 * n + 1]
            sensitive_ranges.append((begin, end))
        write_block(datarate, sensitive_ranges, rate)

        file.write("};\n\n")

    for i in range(len(line_name)):
        rate = int(line_name[i][1:-1])
        write_one_rate(file, version, i, rate, line_number, line_number2, datarate)


    # NOTE: Data Rate Settings
    file.write(f"static struct data_rate_reg_info_t data_rate_settings_{a}_{b}_{c}[] = {{\n")
    for i in range(len(line_name)):
        file.write(f"\t{{\n")
        rate = line_name[i][1:-1]
        if int(rate) <= 1000:
            file.write(f"\t\t/* (({int(rate)} MSpS) * (10^6) * (2.28 bits/symbol)) rounded value */\n")
        else:
            file.write(f"\t\t/* (({str(float(rate) / 1000)} GSpS) * (10^9) * (2.28 bits/symbol)) rounded value */\n")
        file.write(f"\t\t.bandwidth = {int(rate) * 2280000},\n")
        if int(rate) < 1000:
            file.write(f"\t\t.data_rate_reg_array_size = ARRAY_SIZE(datarate_{version}_{int(line_name[i][1:-1])}Msps),\n")
            for j in range(8):
                file.write(f"\t\t.data_rate_reg_array[{j}][0] = datarate_{version}_{int(line_name[i][1:-1])}Msps,\n")
        else:
            datarate_a = str(float(rate) / 1000)[0]
            datarate_b = str(float(rate) / 1000)[2:]
            file.write(f"\t\t.data_rate_reg_array_size = ARRAY_SIZE(datarate_{version}_{datarate_a}p{datarate_b}Gsps),\n")
            for j in range(8):
                file.write(f"\t\t.data_rate_reg_array[{j}][0] = datarate_{version}_{datarate_a}p{datarate_b}Gsps,\n")
        file.write(f"\t}},\n")
    file.write(f"}};\n\n")


    # NOTE: Bist arr, status, settings
    file.write(f'struct csiphy_reg_t bist_3ph_arr_{a}_{b}_{c}[] = {{\n'
               f'\t{{0x0030, 0x1C, 0x00, CSIPHY_DEFAULT_PARAMS}},\n'
               f'\t{{0x0034, 0xFA, 0x00, CSIPHY_DEFAULT_PARAMS}},\n'
               f'\t{{0x0038, 0xD4, 0x00, CSIPHY_DEFAULT_PARAMS}},\n'
               f'\t{{0x003C, 0x59, 0x00, CSIPHY_DEFAULT_PARAMS}},\n'
               f'\t{{0x0058, 0x10, 0x00, CSIPHY_DEFAULT_PARAMS}},\n'
               f'\t{{0x00C8, 0xAA, 0x00, CSIPHY_DEFAULT_PARAMS}},\n'
               f'\t{{0x00D0, 0xAA, 0x00, CSIPHY_DEFAULT_PARAMS}},\n'
               f'\t{{0x00D4, 0x64, 0x00, CSIPHY_DEFAULT_PARAMS}},\n'
               f'\t{{0x00D8, 0x3E, 0x00, CSIPHY_DEFAULT_PARAMS}},\n'
               f'\t{{0x0048, 0x00, 0x00, CSIPHY_DEFAULT_PARAMS}},\n'
               f'\t{{0x004C, 0x07, 0x00, CSIPHY_DEFAULT_PARAMS}},\n'
               f'\t{{0x0050, 0x00, 0x00, CSIPHY_DEFAULT_PARAMS}},\n'
               f'\t{{0x0044, 0xB1, 0x00, CSIPHY_DEFAULT_PARAMS}},\n'
               f'\t{{0x005C, 0x04, 0x00, CSIPHY_DEFAULT_PARAMS}},\n'
               f'\t{{0x0040, 0x85, 0x00, CSIPHY_DEFAULT_PARAMS}},\n'
               f'}};\n\n')

    file.write(f'struct csiphy_reg_t bist_status_arr_{a}_{b}_{c}[] = {{\n'
               f'\t{{0x0344, 0x00, 0x00, CSIPHY_3PH_REGS}},\n'
               f'\t{{0x0744, 0x00, 0x00, CSIPHY_3PH_REGS}},\n'
               f'\t{{0x0B44, 0x00, 0x00, CSIPHY_3PH_REGS}},\n'
               f'\t{{0x00C0, 0x00, 0x00, CSIPHY_2PH_REGS}},\n'
               f'\t{{0x04C0, 0x00, 0x00, CSIPHY_2PH_REGS}},\n'
               f'\t{{0x08C0, 0x00, 0x00, CSIPHY_2PH_REGS}},\n'
               f'\t{{0x0CC0, 0x00, 0x00, CSIPHY_2PH_REGS}},\n'
               f'}};\n\n')

    file.write(f'struct bist_reg_settings_t bist_setting_{a}_{b}_{c} = {{\n'
               f'\t.error_status_val_3ph = 0x10,\n'
               f'\t.error_status_val_2ph = 0x10,\n'
               f'\t.set_status_update_3ph_base_offset = 0x0240,\n'
               f'\t.set_status_update_2ph_base_offset = 0x0050,\n'
               f'\t.bist_status_3ph_base_offset = 0x0344,\n'
               f'\t.bist_status_2ph_base_offset = 0x00C0,\n'
               f'\t.bist_sensor_data_3ph_status_base_offset = 0x0340,\n'
               f'\t.bist_counter_3ph_base_offset = 0x0348,\n'
               f'\t.bist_counter_2ph_base_offset = 0x00C8,\n'
               f'\t.number_of_counters = 2,\n'
               f'\t.num_3ph_bist_settings = ARRAY_SIZE(bist_3ph_arr_{a}_{b}_{c}),\n'
               f'\t.bist_3ph_settings_arry = bist_3ph_arr_{a}_{b}_{c},\n'
               f'\t.bist_2ph_settings_arry = NULL,\n'
               f'\t.num_2ph_bist_settings = 0,\n'
               f'\t.num_status_reg = ARRAY_SIZE(bist_status_arr_{a}_{b}_{c}),\n'
               f'\t.bist_status_arr = bist_status_arr_{a}_{b}_{c},\n'
               f'}};\n\n')

    file.write(f'struct data_rate_settings_t data_rate_delta_table_{a}_{b}_{c} = {{\n'
               f'\t.num_data_rate_settings = ARRAY_SIZE(data_rate_settings_{a}_{b}_{c}),\n'
               f'\t.data_rate_settings = data_rate_settings_{a}_{b}_{c},\n'
               f'}};\n\n')

    file.write(f'struct csiphy_reg_parms_t csiphy_v{a}_{b}_{c} = {{\n'
               f'\t.mipi_csiphy_interrupt_status0_addr = 0x1138,\n'
               f'\t.mipi_csiphy_interrupt_clear0_addr = 0x1058,\n'
               f'\t.mipi_csiphy_glbl_irq_cmd_addr = 0x1028,\n'
               f'\t.size_offset_betn_lanes = 0x400,\n'
               f'\t.status_reg_params = &status_regs_{a}_{b}_{c},\n'
               f'\t.csiphy_common_reg_array_size = ARRAY_SIZE(csiphy_common_reg_{a}_{b}_{c}),\n'
               f'\t.csiphy_reset_enter_array_size = ARRAY_SIZE(csiphy_reset_enter_reg_{a}_{b}_{c}),\n'
               f'\t.csiphy_reset_exit_array_size = ARRAY_SIZE(csiphy_reset_exit_reg_{a}_{b}_{c}),\n'
               f'\t.csiphy_2ph_config_array_size = ARRAY_SIZE(csiphy_2ph_v{a}_{b}_{c}_reg),\n'
               f'\t.csiphy_2ph_clk_cfg_array_size = ARRAY_SIZE(csiphy_2ph_v{a}_{b}_{c}_clk_ln_reg),\n'
               f'\t.csiphy_3ph_config_array_size = ARRAY_SIZE(csiphy_3ph_v{a}_{b}_{c}_reg),\n'
               f'\t.csiphy_interrupt_status_size = ARRAY_SIZE(csiphy_irq_reg_{a}_{b}_{c}),\n'
               f'\t.csiphy_num_common_status_regs = 20,\n'
               f'\t.aon_sel_params = &aon_cam_select_params_{a}_{b}_{c},\n'
               f'}};\n\n')

    file.write(f'struct csiphy_ctrl_t ctrl_reg_{a}_{b}_{c} = {{\n'
               f'\t.csiphy_common_reg = csiphy_common_reg_{a}_{b}_{c},\n'
               f'\t.csiphy_2ph_reg = csiphy_2ph_v{a}_{b}_{c}_reg,\n'
               f'\t.csiphy_2ph_clk_ln_reg = csiphy_2ph_v{a}_{b}_{c}_clk_ln_reg,\n'
               f'\t.csiphy_3ph_reg = csiphy_3ph_v{a}_{b}_{c}_reg,\n'
               f'\t.csiphy_reg = &csiphy_v{a}_{b}_{c},\n'
               f'\t.csiphy_irq_reg = csiphy_irq_reg_{a}_{b}_{c},\n'
               f'\t.csiphy_reset_enter_regs = csiphy_reset_enter_reg_{a}_{b}_{c},\n'
               f'\t.csiphy_reset_exit_regs = csiphy_reset_exit_reg_{a}_{b}_{c},\n'
               f'\t.csiphy_lane_config_reg = csiphy_lane_en_reg_{a}_{b}_{c},\n'
               f'\t.csiphy_ln_offsets[DPHY_DATA_LANE_POS_0] = 0x0000,\n'
               f'\t.csiphy_ln_offsets[DPHY_DATA_LANE_POS_1] = 0x0400,\n'
               f'\t.csiphy_ln_offsets[DPHY_DATA_LANE_POS_2] = 0x0800,\n'
               f'\t.csiphy_ln_offsets[DPHY_DATA_LANE_POS_3] = 0x0C00,\n'
               f'\t.csiphy_ln_offsets[DPHY_CLOCK_LANE_POS] = 0x0E00,\n'
               f'\t.csiphy_ln_offsets[CPHY_LANE_POS_0] = 0x0200,\n'
               f'\t.csiphy_ln_offsets[CPHY_LANE_POS_1] = 0x0600,\n'
               f'\t.csiphy_ln_offsets[CPHY_LANE_POS_2] = 0x0A00,\n'
               f'\t.data_rates_settings_table = &data_rate_delta_table_{a}_{b}_{c},\n'
               f'\t.csiphy_bist_reg = &bist_setting_{a}_{b}_{c},\n'
               f'\t.getclockvoting = get_clk_voting_dynamic,\n'
               f'}};\n\n')

    file.write(f"#endif /* _CAM_CSIPHY_{a}_{b}_{c}_HWREG_H_ */\n")
