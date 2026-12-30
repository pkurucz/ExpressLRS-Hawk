#!/usr/bin/env bash
set -euo pipefail

MODE="${1:-flrc}"
PORT="${2:-/dev/ttyACM2}"
cd "$(dirname "$0")"

/home/paul/.platformio/penv/bin/pio run -e "uut-nopa-${MODE}"
/home/paul/.platformio/penv/bin/pio run -e "uut-nopa-${MODE}" \
  -t upload --upload-port "$PORT"
