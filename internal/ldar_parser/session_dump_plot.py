#!/usr/bin/env python
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.

__version__ = '1.0.1'
__author__ = 'Qualcomm Technologies, Inc.'

"""
ISP Timing Diagram Plotter

This script parses KMD session dump logs and generates timing diagrams for ISP events.

Usage:
    python session_dump_plot.py <log_file>

Arguments:
    log_file    Path to the KMD session dump log file (e.g., log.txt)

Description:
    The script reads a KMD session dump log file and extracts timing information for various
    ISP events including:
    - SOF/EOF (Start/End of Frame) events
    - RUP (Register Update) events
    - EPOCH events (frame boundary markers)
    - DONE events (frame completion)
    - ISP and Sensor timing events
    - CDM_DONE events

    It then generates a timing diagram showing:
    - Signal waveforms for frame boundaries
    - Arrow annotations for key events (RUP, EPOCH, DONE)
    - ISP and Sensor event markers
    - Time interval calculations between events

    The diagram helps visualize the timing relationships between different ISP pipeline stages.

Output:
    - Interactive matplotlib window displaying the timing diagram
    - Console output showing statistics about processed events

Example:
    python session_dump_plot.py log.txt

    This will parse log.txt and display an interactive timing diagram.

Requirements:
    - Python 3.x
    - matplotlib library

Notes:
    - Make sure the CAMIF SOF/EOF event can be captured by turning on the specific ife_csid_debug flags.
      Please run `adb shell "echo 0x6013 > /sys/kernel/debug/camera/ife/ife_csid_debug"`
    - The log file must contain a "State Monitor Dump" section with Index entries
    - Missing timestamps for certain events will generate warnings but won't stop execution
    - The diagram can be zoomed and panned using matplotlib's interactive controls
"""

import re
import matplotlib.pyplot as plt
from matplotlib.pyplot import MultipleLocator
import linecache
import sys

def parse_timestamp(timestamp_str):
    """Parse timestamp string and return float value"""
    try:
        # Handle format like "1753408503: 712547" -> convert to seconds
        parts = timestamp_str.strip().split(':')
        if len(parts) == 2:
            seconds = float(parts[0].strip())
            microseconds = float(parts[1].strip()) / 1000000.0
            return seconds + microseconds
        return float(timestamp_str.strip())
    except (ValueError, AttributeError):
        return None

def safe_split(line, delimiter, index, default=''):
    """Safely split string and get element at index"""
    try:
        parts = line.split(delimiter)
        if index < len(parts):
            return parts[index]
        return default
    except:
        return default

if len(sys.argv) < 2:
    print("Usage: python session_dump_plot.py <log_file>")
    sys.exit(1)

filename = sys.argv[1]

try:
    f = open(filename, mode='r', encoding='utf-8')
except FileNotFoundError:
    print(f"Error: File '{filename}' not found")
    sys.exit(1)
except Exception as e:
    print(f"Error opening file: {e}")
    sys.exit(1)

line = f.readline()

# newdict for sof and eof
newdict = {}
# newdict1 for other event
newdict1 = {}
# timestamp_all format: key: frame value: irq
timestamp_all = {}

index = 1
process_trigger_linenumber = []
frame_id = []

# Flag to track if we're in State Monitor Dump section
in_state_monitor = False
debug_count = 0

while line:
    # Check if we've reached State Monitor Dump section
    if "State Monitor Dump" in line:
        in_state_monitor = True
        print(f"Found State Monitor Dump section at line {index}")
        line = f.readline()
        index += 1
        continue

    # Only process lines in State Monitor Dump section
    if in_state_monitor:
        # Stop if we reach next section (but skip the separator line right after State Monitor Dump)
        if line.strip() and line.strip()[0] == '*' and len(line.strip()) > 10 and line.strip() == '*' * len(line.strip()):
            # This is just a separator line, skip it
            line = f.readline()
            index += 1
            continue

        # Stop if we reach a new section header
        if line.strip() and not line.strip().startswith('Index[') and line.strip().startswith('**'):
            break

        if line.strip().startswith('Index['):
            try:
                # Parse line format: Index[00] Time[1753408503: 712547] : Substate[EPOCH]      Frame[80]   ReqID[79]   evt_type[REG_UPDATE]
                # Extract all content within brackets, stripping whitespace
                line_parts = [match.strip() for match in re.findall(r'\[([^\]]+)\]', line)]

                if len(line_parts) >= 6:
                    index_num = line_parts[0]
                    time_str = line_parts[1]
                    substate = line_parts[2]
                    frame_num = line_parts[3]
                    req_id = line_parts[4]
                    evt_type = line_parts[5]

                    # Parse timestamp
                    timestamp = parse_timestamp(time_str)
                    if timestamp is None:
                        line = f.readline()
                        index += 1
                        continue

                    timestamp_key = f"{timestamp:.6f}"

                    # Handle SOF/EOF events (if they exist in the log)
                    if "SOF" in evt_type:
                        newdict[timestamp_key] = 1
                        timestamp_all[f"{frame_num}_SOF"] = timestamp_key
                    elif "EOF" in evt_type:
                        newdict[timestamp_key] = -1
                        timestamp_all[f"{frame_num}_EOF"] = timestamp_key

                    # Handle other events
                    if "REG_UPDATE" in evt_type:
                        newdict1[timestamp_key] = "RUP"
                        timestamp_all[f"{frame_num}_REG_UPDATE"] = timestamp_key
                    elif "EPOCH" in evt_type:
                        # Store all EPOCH events for display with arrow annotation
                        newdict1[timestamp_key] = "EPOCH"
                        timestamp_all[f"{frame_num}_EPOCH"] = timestamp_key
                    elif "APPLIED" in evt_type:
                        try:
                            req_num = int(req_id)
                            newdict1[timestamp_key] = f"req#{req_num}\nframe#{frame_num}"
                            timestamp_all[f"{frame_num}_APPLIED"] = timestamp_key
                        except ValueError:
                            pass
                    elif "DONE" in evt_type:
                        newdict1[timestamp_key] = "DONE"
                        timestamp_all[f"{frame_num}_DONE"] = timestamp_key
                    elif "CDM_DONE" in evt_type:
                        newdict1[timestamp_key] = "cdm_done"
                        timestamp_all[f"{frame_num}_CDM_DONE"] = timestamp_key
                    elif "ERROR" in evt_type:
                        newdict1[timestamp_key] = "ERROR"
                        timestamp_all[f"{frame_num}_ERROR"] = timestamp_key

            except Exception as e:
                print(f"Warning: Error parsing line {index}: {e}")
                pass

    # CRM get crm frame id and timestamp (before State Monitor section)
    if not in_state_monitor and line.strip().startswith('Req'):
        try:
            crm_line_split = line.split(":")
            if len(crm_line_split) >= 6 and "PROCESS_TRIGGER" in line:
                process_trigger_linenumber.append(index)
                # Extract frame ID
                frame_match = re.search(r'FrameID:\s*(\d+)', line)
                if frame_match:
                    frame_id.append(int(frame_match.group(1)))
                    # Extract timestamp
                    ts_match = re.search(r'TS:\s*(\d+:\d+)', line)
                    if ts_match:
                        ts = parse_timestamp(ts_match.group(1))
                        if ts:
                            timestamp_all[f"{frame_match.group(1)}_PROCESS_TRIGGER"] = f"{ts:.6f}"
        except Exception as e:
            print(f"Warning: Error parsing CRM line {index}: {e}")
            pass

    if "ISP Context" in line or "ISP_OUT_FENCE" in line:
        process_trigger_linenumber.append(index - 1)

    index += 1
    line = f.readline()

f.close()

# Get CRM apply isp and sensor timestamp
crm_timestamp = {}
frame_id2 = []

for i in range(len(process_trigger_linenumber) - 1):
    for j in range(process_trigger_linenumber[i], process_trigger_linenumber[i + 1]):
        try:
            text = linecache.getline(filename, j)
            if not text:
                continue

            # Extract frame ID from first line
            if j == process_trigger_linenumber[i]:
                frame_match = re.search(r'FrameID:\s*(\d+)', text)
                if frame_match:
                    frame_id2.append(int(frame_match.group(1)))

            # Look for cam-isp and cam-sensor entries
            if "cam-isp" in text:
                ts_match = re.search(r'TS:\s*(\d+:\d+)', text)
                req_match = re.search(r'Req:\s*(\d+)', text)
                if ts_match and req_match:
                    ts = parse_timestamp(ts_match.group(1))
                    if ts and frame_id2:
                        crm_timestamp[f"{req_match.group(1)}_isp"] = f"{ts:.6f}"
                        timestamp_all[f"{frame_id2[0]}_ISP"] = f"{ts:.6f}"

            elif "cam-sensor" in text:
                ts_match = re.search(r'TS:\s*(\d+:\d+)', text)
                req_match = re.search(r'Req:\s*(\d+)', text)
                if ts_match and req_match:
                    ts = parse_timestamp(ts_match.group(1))
                    if ts and frame_id2:
                        crm_timestamp[f"{req_match.group(1)}_sensor"] = f"{ts:.6f}"
                        timestamp_all[f"{frame_id2[0]}_SENSOR"] = f"{ts:.6f}"
        except Exception as e:
            print(f"Warning: Error processing CRM data at line {j}: {e}")
            continue

    if frame_id2:
        frame_id2.pop(0)

# Check if we have data to plot
if not newdict1:
    print("Error: No valid data found in State Monitor Dump section")
    print("Please check if the log file contains 'State Monitor Dump' section with Index entries")
    sys.exit(1)

# If no SOF/EOF events, create synthetic ones based on EPOCH events for visualization
if not newdict:
    print("Note: No SOF/EOF events found, using EPOCH events for frame boundaries")
    # Create synthetic SOF/EOF from EPOCH events
    epoch_times = [(k, v) for k, v in timestamp_all.items() if '_EPOCH' in k]
    for i, (key, timestamp) in enumerate(sorted(epoch_times, key=lambda x: float(x[1]))):
        frame_num = key.split('_')[0]
        ts_float = float(timestamp)
        # Create SOF slightly before EPOCH
        sof_ts = f"{ts_float - 0.001:.6f}"
        newdict[sof_ts] = 1
        timestamp_all[f"{frame_num}_SOF"] = sof_ts
        # Create EOF slightly after DONE if it exists
        done_key = f"{frame_num}_DONE"
        if done_key in timestamp_all:
            eof_ts = f"{float(timestamp_all[done_key]) + 0.001:.6f}"
            newdict[eof_ts] = -1
            timestamp_all[f"{frame_num}_EOF"] = eof_ts

list_crm_timestamp = list(crm_timestamp.keys())
flag_crm_timestamp = list(crm_timestamp.values())

list_date = list(newdict.keys())
flag = list(newdict.values())

list_date1 = list(newdict1.keys())
flag1 = list(newdict1.values())

# Create the plot
fig = plt.figure(figsize=(12, 3))
ax = fig.add_subplot(111)
plt.title("ISP timing diagram", fontsize=18)
plt.xlabel('time (seconds)')
plt.ylabel('signal')
xss = []
y = []

# Plot SOF/EOF signals
for i in range(len(list_date)):
    try:
        if flag[i] == 1:  # SOF
            xs = float(list_date[i])
            if xss:
                xss.append(xs)
                y.append(0)
                plt.plot(xss, y, color='black', linewidth=1.5)
                xss.pop(0)
                y.pop(0)
            xss = [xs, xs]
            y = [0, 1]
            plt.plot(xss, y, color='black', linewidth=1.5)
            xss.pop(0)
            y.pop(0)

        if flag[i] == -1:  # EOF
            xs = float(list_date[i])
            xss.append(xs)
            y.append(1)
            plt.plot(xss, y, color='black', linewidth=1.5)
            xss.pop(0)
            y.pop(0)
            xss.append(xs)
            y.append(0)
            plt.plot(xss, y, color='black', linewidth=1.5)
            xss.pop(0)
            y.pop(0)
    except (ValueError, IndexError) as e:
        print(f"Warning: Error plotting SOF/EOF at index {i}: {e}")
        continue

# Plot other events
for i in range(len(list_date1)):
    try:
        timestamp = float(list_date1[i])
        if "frame" in flag1[i]:
            plt.annotate(flag1[i], xy=(timestamp, 1), xytext=(timestamp, 0.25), va="center",
                         ha="center", arrowprops=dict(arrowstyle='<-', color='white'),
                         fontsize=7)
        elif flag1[i] == 'RUP':
            # Draw arrow from signal line upward
            plt.annotate("", xy=(timestamp, 1), xytext=(timestamp, 1.75),
                         arrowprops=dict(arrowstyle='->'), fontsize=10)
            # Place text label above the arrow
            plt.annotate('RUP', xy=(timestamp, 1.75), xytext=(timestamp, 1.75),
                         va="bottom", ha="center", fontsize=10)
        elif flag1[i] == 'DONE':
            # Draw arrow from signal line upward
            plt.annotate("", xy=(timestamp, 1), xytext=(timestamp, 1.25),
                         arrowprops=dict(arrowstyle='->'), fontsize=10)
            # Place text label above the arrow
            plt.annotate('DONE', xy=(timestamp, 1.25), xytext=(timestamp, 1.25),
                         va="bottom", ha="center", fontsize=10)
        elif flag1[i] == 'EPOCH':
            # Draw arrow from signal line upward (same style as RUP and DONE)
            plt.annotate("", xy=(timestamp, 1), xytext=(timestamp, 1.5),
                         arrowprops=dict(arrowstyle='->'), fontsize=10)
            # Place text label above the arrow
            plt.annotate('EPOCH', xy=(timestamp, 1.5), xytext=(timestamp, 1.5),
                         va="bottom", ha="center", fontsize=10)
        elif flag1[i] == 'cdm_done':
            plt.annotate(flag1[i], xy=(timestamp, 1), xytext=(timestamp, 1.625), va="center",
                         ha="center", arrowprops=dict(arrowstyle='->'),
                         fontsize=10)
        elif flag1[i] == 'ERROR':
            plt.annotate(flag1[i], xy=(timestamp, 1), xytext=(timestamp, 1.875), va="center",
                         ha="center", arrowprops=dict(arrowstyle='->', color='red'),
                         fontsize=10, color='red')
        else:
            plt.annotate(flag1[i], xy=(timestamp, 1), xytext=(timestamp, 1.75), va="center",
                         ha="center", arrowprops=dict(arrowstyle='->'),
                         fontsize=10)
    except (ValueError, IndexError) as e:
        print(f"Warning: Error plotting event at index {i}: {e}")
        continue

# Mark ISP and sensor (same style as RUP, DONE, EPOCH)
for i in range(len(list_crm_timestamp)):
    try:
        timestamp = float(flag_crm_timestamp[i])
        if i % 2 == 0:  # ISP (blue)
            # Draw arrow from signal line downward
            plt.annotate("", xy=(timestamp, 1), xytext=(timestamp, 0.5),
                         arrowprops=dict(arrowstyle='->', color='blue'), fontsize=10)
            # Place text label below the arrow
            plt.annotate(list_crm_timestamp[i], xy=(timestamp, 0.5), xytext=(timestamp, 0.5),
                         va="top", ha="center", fontsize=8, color='blue')
        else:  # Sensor (gold)
            # Draw arrow from signal line downward
            plt.annotate("", xy=(timestamp, 1), xytext=(timestamp, 0.75),
                         arrowprops=dict(arrowstyle='->', color='gold'), fontsize=10)
            # Place text label below the arrow
            plt.annotate(list_crm_timestamp[i], xy=(timestamp, 0.75), xytext=(timestamp, 0.75),
                         va="top", ha="center", fontsize=8, color='gold')
    except (ValueError, IndexError) as e:
        print(f"Warning: Error plotting CRM timestamp at index {i}: {e}")
        continue

# Mark time interval between events
for i in range(len(frame_id)):
    try:
        frame_str = str(frame_id[i])

        # Check if all required timestamps exist
        required_keys = [f"{frame_str}_SOF", f"{frame_str}_REG_UPDATE", f"{frame_str}_EPOCH",
                        f"{frame_str}_DONE", f"{frame_str}_ISP", f"{frame_str}_SENSOR",
                        f"{frame_str}_PROCESS_TRIGGER", f"{frame_str}_APPLIED"]

        missing_keys = [key for key in required_keys if key not in timestamp_all]
        if missing_keys:
            print(f"Warning: Missing timestamps for frame {frame_str}: {missing_keys}")
            continue

        # Calculate deltas
        sof_ts = float(timestamp_all[f"{frame_str}_SOF"])
        delta_rup = (float(timestamp_all[f"{frame_str}_REG_UPDATE"]) - sof_ts) * 1000
        delta_epoch = (float(timestamp_all[f"{frame_str}_EPOCH"]) - sof_ts) * 1000
        delta_done = (float(timestamp_all[f"{frame_str}_DONE"]) - sof_ts) * 1000

        epoch_ts = float(timestamp_all[f"{frame_str}_EPOCH"])
        delta_isp = (float(timestamp_all[f"{frame_str}_ISP"]) - epoch_ts) * 1000
        delta_sensor = (float(timestamp_all[f"{frame_str}_SENSOR"]) - epoch_ts) * 1000
        delta_process = (float(timestamp_all[f"{frame_str}_PROCESS_TRIGGER"]) - epoch_ts) * 1000

        # CDM_DONE might not always exist or might have invalid timestamp
        delta_cdm_str = "N/A"
        if f"{frame_str}_CDM_DONE" in timestamp_all:
            isp_ts = float(timestamp_all[f"{frame_str}_ISP"])
            cdm_ts = float(timestamp_all[f"{frame_str}_CDM_DONE"])
            delta_cdm = (cdm_ts - isp_ts) * 1000
            # Check if CDM_DONE timestamp is valid (should be after ISP and within reasonable range)
            # If delta is negative or too large (>100ms), it's likely an invalid/stale timestamp
            if -1.0 < delta_cdm < 100.0:
                delta_cdm_str = f"{delta_cdm:.3f}"
            else:
                delta_cdm_str = "N/A"

        annotation_text = (f"SOF-RUP: {delta_rup:.3f} ms\n"
                          f"SOF-EPOCH: {delta_epoch:.3f} ms\n"
                          f"SOF-DONE: {delta_done:.3f} ms\n"
                          f"EPOCH-PRO: {delta_process:.3f} ms\n"
                          f"EPOCH-ISP: {delta_isp:.3f} ms\n"
                          f"ISP-CDM: {delta_cdm_str} ms\n"
                          f"EPOCH-SENSOR: {delta_sensor:.3f} ms")

        applied_ts = float(timestamp_all[f"{frame_str}_APPLIED"])
        # Increase horizontal spacing between frames by using frame index
        # Each frame gets additional offset to prevent text overlap
        x_offset = i * 0.003  # Add 3ms offset per frame

        # Add a visible connection line from annotation text to the frame
        plt.annotate(annotation_text,
                     xy=(applied_ts, 0.25),  # Point to the frame marker position
                     xytext=(applied_ts - 0.025 + x_offset, -0.25),
                     va="center", ha="left", fontsize=7,
                     arrowprops=dict(arrowstyle='->', color='gray', lw=1, alpha=0.6))
    except (KeyError, ValueError, IndexError) as e:
        print(f"Warning: Error calculating intervals for frame {frame_id[i]}: {e}")
        continue

plt.ylim(-0.5, 2)
x_major_locator = MultipleLocator(0.015)
ax = plt.gca()
ax.xaxis.set_major_locator(x_major_locator)
fig.autofmt_xdate()
plt.tight_layout()
plt.show()

print(f"\nProcessed {len(newdict)} SOF/EOF events and {len(newdict1)} other events")
print(f"Found {len(frame_id)} frames with complete timing data")
