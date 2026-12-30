#!/usr/bin/env bash
set -euo pipefail

PORT="${1:-/dev/ttyACM2}"
cd "$(dirname "$0")/../src"

ENVIRONMENT="Unified_G_NiceRF_LR2021_ESP32S3_RX_via_UART"
export ELRS_UNIFIED_CONFIG="pkurucz.rx_2400.rx-pkurucz-g-nicerf-lr2021-nopa-s3"

/home/paul/.platformio/penv/bin/pio run -e "$ENVIRONMENT"
/home/paul/.platformio/penv/bin/pio run -e "$ENVIRONMENT" -t upload --upload-port "$PORT"
