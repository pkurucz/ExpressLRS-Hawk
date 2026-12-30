#!/usr/bin/env bash
set -euo pipefail

if [[ -n "${1:-}" ]]; then
  PORT="$1"
else
  PORT=""
  for candidate in /dev/ttyACM* /dev/ttyUSB*; do
    [[ -e "$candidate" ]] || continue
    if udevadm info -q property -n "$candidate" 2>/dev/null | rg -q '^ID_VENDOR_ID=303a$'; then
      PORT="$candidate"
      break
    fi
  done
  if [[ -z "$PORT" ]]; then
    echo "No ESP32-S3 USB-JTAG serial endpoint found" >&2
    exit 1
  fi
fi
cd "$(dirname "$0")/../src"
ENVIRONMENT="Unified_G_NiceRF_LR2021_ESP32S3_RX_via_UART"
export ELRS_UNIFIED_CONFIG="pkurucz.rx_2400.rx-pkurucz-g-nicerf-lr2021-s3"
/home/paul/.platformio/penv/bin/pio run -e "$ENVIRONMENT"
/home/paul/.platformio/penv/bin/pio run -e "$ENVIRONMENT" -t upload --upload-port "$PORT"
