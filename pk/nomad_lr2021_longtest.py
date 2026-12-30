#!/usr/bin/env python3
import argparse
import string
import json
import math
import math
import re
import signal
import sys
import time
from pathlib import Path

import serial


BASE_MODES = (
    ("900-GFSK-1000", 1000),
    ("900-LoRa-250", 250),
    ("900-LoRa-200-fullres", 200),
    ("900-LoRa-200", 200),
    ("900-LoRa-100-fullres", 100),
    ("900-LoRa-100", 100),
    ("900-LoRa-50", 50),
    ("900-LoRa-25", 25),
    ("900-LoRa-50-DVDA", 50),
    ("2400-GFSK-1000", 1000),
    ("2400-GFSK-500-DVDA", 500),
    ("2400-GFSK-250-DVDA", 250),
    ("2400-LoRa-500", 500),
    ("2400-LoRa-333-fullres", 333),
    ("2400-LoRa-250", 250),
    ("2400-LoRa-150", 150),
    ("2400-LoRa-100-fullres", 100),
    ("2400-LoRa-50", 50),
)
MODES = {
    phase: (BASE_MODES[phase // 2][0], BASE_MODES[phase // 2][1], phase % 2 + 1)
    for phase in range(len(BASE_MODES) * 2)
}

FLOAT_FIELDS = {"r1_rssi", "r1_snr", "r2_rssi", "r2_snr"}
INT_FIELDS = {
    "phase", "rate", "path", "state", "connected_ms", "good", "hw_crc", "ota_crc",
    "tx_packets", "r1_tx", "r1_rx", "r1_fail", "r2_tx", "r2_rx", "r2_fail",
}


def parse_nomad(line):
    prefix = line.find("NOMAD_BENCH ")
    if prefix < 0:
        return None
    line = line[prefix:]
    values = {}
    for key, value in re.findall(r"(\w+)=([A-Za-z0-9_.-]+)", line):
        if key in FLOAT_FIELDS:
            values[key] = float(value)
        elif key in INT_FIELDS:
            values[key] = int(value)
        elif key == "mode":
            values[key] = value
    return values if "phase" in values else None


def parse_uut(line):
    fields = line.strip().split("\t")
    if len(fields) < 6:
        return None
    try:
        count, rssi, snr, snr_max, tx_count, fail = map(float, fields[:6])
    except ValueError:
        return None
    return {
        "rx": count,
        "rssi": rssi,
        "snr": snr,
        "snr_max": snr_max,
        "tx": tx_count,
        "fail": fail,
    }


def blank_phase(index):
    return {
        "phase": index,
        "mode": MODES[index][0],
        "expected_rate_hz": MODES[index][1],
        "antenna_path": MODES[index][2],
        "connected_ms": 0,
        "nomad_tx_packets": 0,
        "nomad_tx_packets_baseline": None,
        "nomad_good_downlink": 0,
        "nomad_good_downlink_baseline": None,
        "nomad_hw_crc_errors": 0,
        "nomad_ota_crc_errors": 0,
        "nomad_radio1_tx": 0,
        "nomad_radio1_rx": 0,
        "nomad_radio2_tx": 0,
        "nomad_radio2_rx": 0,
        "nomad_radio1_fail": 0,
        "nomad_radio2_fail": 0,
        "nomad_radio1_rssi_weighted": 0.0,
        "nomad_radio1_rssi_sum": 0.0,
        "nomad_radio1_rssi_sumsq": 0.0,
        "nomad_radio1_rssi_samples": 0,
        "nomad_radio2_rssi_weighted": 0.0,
        "nomad_radio2_rssi_sum": 0.0,
        "nomad_radio2_rssi_sumsq": 0.0,
        "nomad_radio2_rssi_samples": 0,
        "uut_rx_packets": 0,
        "uut_tx_packets": 0,
        "uut_fail": 0,
        "uut_rssi_weighted": 0.0,
        "uut_rssi_sum": 0.0,
        "uut_rssi_sumsq": 0.0,
        "uut_rssi_samples": 0,
        "last_nomad_report": 0.0,
        "last_uut_report": 0.0,
        "complete": False,
        "skipped": False,
        "failure_reason": None,
    }


def apply_nomad(record, phase):
    if record["state"] == 0 and phase["nomad_tx_packets_baseline"] is None:
        phase["nomad_tx_packets_baseline"] = record["tx_packets"]
        phase["nomad_good_downlink_baseline"] = record["good"]
    phase["connected_ms"] = max(phase["connected_ms"], record["connected_ms"])
    phase["nomad_tx_packets"] = max(phase["nomad_tx_packets"], record["tx_packets"])
    phase["nomad_good_downlink"] = max(phase["nomad_good_downlink"], record["good"])
    phase["nomad_hw_crc_errors"] = max(phase["nomad_hw_crc_errors"], record["hw_crc"])
    phase["nomad_ota_crc_errors"] = max(phase["nomad_ota_crc_errors"], record["ota_crc"])
    for index in (1, 2):
        prefix = f"r{index}"
        phase[f"nomad_radio{index}_tx"] += record[f"{prefix}_tx"]
        phase[f"nomad_radio{index}_rx"] += record[f"{prefix}_rx"]
        phase[f"nomad_radio{index}_fail"] += record[f"{prefix}_fail"]
        phase[f"nomad_radio{index}_rssi_weighted"] += (
            record[f"{prefix}_rssi"] * record[f"{prefix}_rx"])
        if record[f"{prefix}_rx"] > 0:
            phase[f"nomad_radio{index}_rssi_sum"] += record[f"{prefix}_rssi"]
            phase[f"nomad_radio{index}_rssi_sumsq"] += record[f"{prefix}_rssi"] ** 2
            phase[f"nomad_radio{index}_rssi_samples"] += 1
    phase["last_nomad_report"] = time.time()


def apply_uut(record, phase):
    phase["uut_rx_packets"] += record["rx"]
    phase["uut_tx_packets"] += record["tx"]
    phase["uut_fail"] += record["fail"]
    phase["uut_rssi_weighted"] += record["rssi"] * record["rx"]
    if record["rx"] > 0:
        phase["uut_rssi_sum"] += record["rssi"]
        phase["uut_rssi_sumsq"] += record["rssi"] ** 2
        phase["uut_rssi_samples"] += 1
    phase["last_uut_report"] = time.time()


def finalize(phase):
    for index in (1, 2):
        count = phase[f"nomad_radio{index}_rx"]
        phase[f"nomad_radio{index}_mean_rssi_dbm"] = (
            phase[f"nomad_radio{index}_rssi_weighted"] / count if count else None)
        samples = phase[f"nomad_radio{index}_rssi_samples"]
        phase[f"nomad_radio{index}_sample_stddev_db"] = None
        if samples > 1:
            total = phase[f"nomad_radio{index}_rssi_sum"]
            squared = phase[f"nomad_radio{index}_rssi_sumsq"]
            phase[f"nomad_radio{index}_sample_stddev_db"] = math.sqrt(
                max(0, (squared - total * total / samples) / (samples - 1)))
    count = phase["uut_rx_packets"]
    phase["uut_mean_rssi_dbm"] = (
        phase["uut_rssi_weighted"] / count if count else None)
    samples = phase["uut_rssi_samples"]
    phase["uut_sample_stddev_db"] = None
    if samples > 1:
        total = phase["uut_rssi_sum"]
        squared = phase["uut_rssi_sumsq"]
        phase["uut_sample_stddev_db"] = math.sqrt(
            max(0, (squared - total * total / samples) / (samples - 1)))
    tx_baseline = phase["nomad_tx_packets_baseline"] or 0
    good_baseline = phase["nomad_good_downlink_baseline"] or 0
    phase["connected_nomad_tx_packets"] = max(
        0, phase["nomad_tx_packets"] - tx_baseline)
    phase["connected_nomad_good_downlink"] = max(
        0, phase["nomad_good_downlink"] - good_baseline)
    phase["uplink_missing_packets"] = max(
        0, phase["connected_nomad_tx_packets"] - phase["uut_rx_packets"])
    phase["downlink_missing_packets"] = max(
        0, phase["uut_tx_packets"] - phase["connected_nomad_good_downlink"])
    selected_tx = phase[
        "nomad_radio1_tx" if phase["antenna_path"] == 1 else "nomad_radio2_tx"]
    phase["selected_nomad_tx_path_used"] = selected_tx > 0
    phase["both_nomad_rx_paths_used"] = (
        phase["nomad_radio1_rx"] > 0 and phase["nomad_radio2_rx"] > 0)
    phase["connected_duration_pass"] = phase["connected_ms"] >= 600000
    return phase


def read_lines(device, buffer):
    buffer += device.read(device.in_waiting).decode("ascii", errors="replace")
    lines = buffer.split("\n")
    return lines[:-1], lines[-1]


def selection_command(index):
    alphabet = string.digits + string.ascii_uppercase
    return alphabet[index].encode()


def select_phase(device, index):
    command = selection_command(index)
    for _ in range(20):
        device.write(command)
        time.sleep(0.05)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--nomad-port", default="/dev/ttyUSB1")
    parser.add_argument("--uut-port", default="/dev/ttyACM2")
    parser.add_argument("--output-dir", type=Path, default=Path("pk/nomad-longtest-results"))
    parser.add_argument("--nomad-baud", type=int, default=460800)
    parser.add_argument("--uut-baud", type=int, default=460800)
    parser.add_argument("--start-phase", type=int, default=0)
    parser.add_argument("--phase-list", type=str)
    parser.add_argument("--no-connect-timeout-s", type=float, default=120)
    args = parser.parse_args()

    run_name = time.strftime("%Y%m%d-%H%M%S")
    output = args.output_dir / run_name
    output.mkdir(parents=True, exist_ok=False)
    nomad_log = (output / "nomad.raw.log").open("w", buffering=1)
    uut_log = (output / "uut.raw.log").open("w", buffering=1)
    summary_path = output / "summary.json"
    phases = [blank_phase(index) for index in range(len(MODES))]
    if args.phase_list:
        try:
            run_order = [int(value) for value in args.phase_list.split(",")]
        except ValueError:
            parser.error("--phase-list must be comma-separated integers")
    else:
        run_order = list(range(args.start_phase, len(phases)))
    if not run_order or any(not 0 <= phase < len(MODES) for phase in run_order):
        parser.error(f"selected phases must be between 0 and {len(MODES) - 1}")
    if len(set(run_order)) != len(run_order):
        parser.error("--phase-list cannot contain duplicates")
    selected = set(run_order)
    for index, phase in enumerate(phases):
        if index not in selected:
            phase["complete"] = True
            phase["skipped"] = True
    if not args.phase_list and not 0 <= args.start_phase < len(MODES):
        parser.error(f"--start-phase must be between 0 and {len(MODES) - 1}")
    current = run_order[0]
    stopped = False

    nomad = serial.Serial(args.nomad_port, args.nomad_baud, timeout=0)
    uut = serial.Serial(args.uut_port, args.uut_baud, timeout=0)

    def stop(_signum=None, _frame=None):
        nonlocal stopped
        stopped = True

    signal.signal(signal.SIGINT, stop)
    signal.signal(signal.SIGTERM, stop)

    for device in (nomad, uut):
        device.dtr = False
        device.rts = True
    time.sleep(0.2)
    for device in (nomad, uut):
        device.rts = False
        device.reset_input_buffer()

    nomad_buffer = ""
    uut_buffer = ""
    try:
        selection_pending = None
        time.sleep(3)
        select_phase(nomad, run_order[0])
        selected_at = time.monotonic()
        last_connected_progress = 0
        last_progress_at = selected_at
        time.sleep(0.2)
        uut.dtr = False
        uut.rts = True
        time.sleep(0.2)
        uut.rts = False
        while not stopped and not all(phase["complete"] for phase in phases):
            nomad_lines, nomad_buffer = read_lines(nomad, nomad_buffer)
            uut_lines, uut_buffer = read_lines(uut, uut_buffer)
            now = time.monotonic()
            for line in nomad_lines:
                text = line.rstrip("\r")
                nomad_log.write(f"{now:.6f} {text}\n")
                if "NOMAD_BENCH_PHASE_END" in text:
                    phase_match = re.search(
                        r"phase=(\d+).*?connected_ms=(\d+)", text)
                    if phase_match:
                        finished = int(phase_match[1])
                        phases[finished]["complete"] = True
                        phases[finished]["connected_ms"] = max(
                            phases[finished]["connected_ms"],
                            int(phase_match[2]))
                        next_phase = finished + 1
                        try:
                            next_index = run_order.index(finished) + 1
                            next_phase = run_order[next_index]
                            selection_pending = next_phase
                        except (ValueError, IndexError):
                            pass
                record = parse_nomad(text)
                if record:
                    current = record["phase"]
                    if current >= len(phases):
                        raise RuntimeError(f"unexpected phase {current}")
                    if (record["mode"] != phases[current]["mode"] or
                            record["path"] != phases[current]["antenna_path"]):
                        raise RuntimeError(
                            f"mode/path mismatch: phase {current} got "
                            f"{record['mode']} path {record['path']}")
                    apply_nomad(record, phases[current])

            for line in uut_lines:
                text = line.rstrip("\r")
                uut_log.write(f"{now:.6f} {text}\n")
                record = parse_uut(text)
                if record:
                    apply_uut(record, phases[current])

            summary_path.write_text(json.dumps(
                [finalize(dict(phase)) for phase in phases], indent=2))
            if selection_pending is not None:
                select_phase(nomad, selection_pending)
                current = selection_pending
                selected_at = time.monotonic()
                last_connected_progress = 0
                last_progress_at = selected_at
                time.sleep(0.1)
                uut.dtr = False
                uut.rts = True
                time.sleep(0.2)
                uut.rts = False
                selection_pending = None
            connected_ms = phases[current]["connected_ms"]
            if connected_ms > last_connected_progress:
                last_connected_progress = connected_ms
                last_progress_at = time.monotonic()
            if (not phases[current]["complete"] and
                    connected_ms < 600000 and
                    time.monotonic() - last_progress_at >= args.no_connect_timeout_s):
                phases[current]["complete"] = True
                phases[current]["failure_reason"] = (
                    f"NO_CONNECTED_PROGRESS_{args.no_connect_timeout_s:g}s")
                summary_path.write_text(json.dumps(
                    [finalize(dict(phase)) for phase in phases], indent=2))
                try:
                    next_index = run_order.index(current) + 1
                    selection_pending = run_order[next_index]
                except (ValueError, IndexError):
                    pass
            time.sleep(0.01)
    finally:
        try:
            nomad.write(b"x")
            time.sleep(0.2)
        finally:
            nomad.close()
            uut.close()
            nomad_log.close()
            uut_log.close()

    result = [finalize(dict(phase)) for phase in phases]
    summary_path.write_text(json.dumps(result, indent=2))
    failures = []
    for phase in result:
        if phase["skipped"]:
            continue
        if phase["failure_reason"]:
            failures.append(
                f"phase {phase['phase']} failed: {phase['failure_reason']}")
        if not phase["complete"]:
            failures.append(f"phase {phase['phase']} incomplete")
        if not phase["connected_duration_pass"]:
            failures.append(f"phase {phase['phase']} under 600000 connected ms")
        if not phase["selected_nomad_tx_path_used"]:
            failures.append(
                f"phase {phase['phase']} did not use selected Nomad TX path "
                f"{phase['antenna_path']}")
        if not phase["both_nomad_rx_paths_used"]:
            failures.append(f"phase {phase['phase']} did not receive on both Nomad paths")
    if stopped:
        failures.append("run interrupted")
    if failures:
        print("\n".join(failures), file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
