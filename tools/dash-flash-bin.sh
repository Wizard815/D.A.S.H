#!/usr/bin/env bash
# Builds DASH for the Freenove 4.0" board and merges it into one file to
# flash at address 0x0 (browser flasher or esptool). Run from the repo root:
#   tools/dash-flash-bin.sh [out.bin]
set -euo pipefail
out=$(realpath -m "${1:-dash-freenove40.bin}")
cd "$(dirname "$0")/../firmware"
pio run -e freenove_40
b=.pio/build/freenove_40
boot_app0=$(find ~/.platformio/packages/framework-arduinoespressif32/tools/partitions -name boot_app0.bin | head -1)
python3 ~/.platformio/packages/tool-esptoolpy/esptool.py --chip esp32 merge_bin -o "$out" \
  --flash_mode dio --flash_freq 40m --flash_size 4MB \
  0x1000 "$b/bootloader.bin" 0x8000 "$b/partitions.bin" 0xe000 "$boot_app0" 0x10000 "$b/firmware.bin"
echo "Flash $out at 0x0"
