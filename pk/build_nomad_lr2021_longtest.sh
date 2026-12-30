#!/usr/bin/env bash
set -euo pipefail

ACTION="${1:-build}"
NOMAD_PORT="${2:-/dev/ttyUSB1}"
UUT_PORT="${3:-/dev/ttyACM2}"
BENCH_UID="${LR2021_BENCH_UID:?Set LR2021_BENCH_UID to the four-to-six byte comma-separated UID}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/pk/nomad-longtest-build"
PIO="${PIO:-/home/paul/.platformio/penv/bin/pio}"
PYTHON="${PYTHON:-/home/paul/.platformio/penv/bin/python}"
ESPTOOL="${ESPTOOL:-/home/paul/.platformio/packages/tool-esptoolpy/esptool.py}"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/expresslrs-nomad-longtest.XXXXXX")"
trap 'rm -rf "$TMP"' EXIT

case "$ACTION" in
  build|flash) ;;
  *)
    echo "Usage: $0 [build|flash] [nomad-port] [uut-port]" >&2
    exit 2
    ;;
esac

if [[ ! -f "$ROOT/src/hardware/RX/PKurucz G-NiceRF LR2021 NOPA ESP32S3.json" ]]; then
  echo "Missing UUT hardware profile: PKurucz G-NiceRF LR2021 NOPA ESP32S3.json" >&2
  exit 1
fi

rsync -a \
  --exclude='.pio/' \
  --exclude='.git/' \
  --exclude='*.sync-conflict-*' \
  "$ROOT/src/" "$TMP/"

if [[ -d "$ROOT/src/.pio/libdeps" ]]; then
  mkdir -p "$TMP/.pio/libdeps"
  for environment in \
    Unified_ESP32_LR1121_TX_via_UART \
    Unified_G_NiceRF_LR2021_ESP32S3_RX_via_UART
  do
    if [[ -d "$ROOT/src/.pio/libdeps/$environment" ]]; then
      cp -a "$ROOT/src/.pio/libdeps/$environment" "$TMP/.pio/libdeps/"
    fi
  done
fi

pushd "$TMP" >/dev/null
ELRS_UNIFIED_CONFIG="radiomaster.tx_dual.nomad" \
PLATFORMIO_BUILD_FLAGS="-DDEBUG_NOMAD_LONG_BENCH=1 -DDEBUG_TX_FREERUN -DDEBUG_LOG -DDEBUG_RCVR_SIGNAL_STATS" \
  "$PIO" run -e Unified_ESP32_LR1121_TX_via_UART
"$PYTHON" python/binary_configurator.py \
  --target radiomaster.tx_dual.nomad \
  --phrase "$BENCH_UID" \
  --airport-baud 460800 \
  .pio/build/Unified_ESP32_LR1121_TX_via_UART/firmware.bin
mkdir -p "$OUT"
cp .pio/build/Unified_ESP32_LR1121_TX_via_UART/firmware.bin "$OUT/nomad.bin"

ELRS_UNIFIED_CONFIG="pkurucz.rx_2400.rx-pkurucz-g-nicerf-lr2021-nopa-s3" \
  "$PIO" run -e Unified_G_NiceRF_LR2021_ESP32S3_RX_via_UART
"$PYTHON" python/binary_configurator.py \
  --target pkurucz.rx_2400.rx-pkurucz-g-nicerf-lr2021-nopa-s3 \
  --phrase "$BENCH_UID" \
  .pio/build/Unified_G_NiceRF_LR2021_ESP32S3_RX_via_UART/firmware.bin

cp .pio/build/Unified_G_NiceRF_LR2021_ESP32S3_RX_via_UART/firmware.bin "$OUT/uut.bin"

if [[ "$ACTION" == "flash" ]]; then
  "$PYTHON" "$ESPTOOL" \
    --chip esp32s3 --port "$UUT_PORT" --baud 460800 \
    --before default_reset --after hard_reset \
    write_flash 0x10000 "$OUT/uut.bin"
  "$PYTHON" "$ESPTOOL" \
    --chip esp32 --port "$NOMAD_PORT" --baud 460800 \
    --before default_reset --after no_reset \
    write_flash 0x10000 "$OUT/nomad.bin"
  "$PYTHON" "$ESPTOOL" \
    --chip esp32 --port "$NOMAD_PORT" --baud 460800 \
    --before default_reset --after hard_reset \
    erase_region 0xf000 0x1000
fi
popd >/dev/null

echo "Long-test firmware: $OUT"
