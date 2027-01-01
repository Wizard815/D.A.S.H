#!/bin/sh
# Downloads the libraries the simulators build, at the versions the firmware
# pins (firmware/platformio.ini, WATCH's idf_component.yml), into ./deps.
set -eu
out=${1:-deps}
tmp=$(mktemp -d)
python3 -m venv "$tmp/venv"
"$tmp/venv/bin/pip" -q install platformio==6.1.19
mkdir -p "$out"
PLATFORMIO_CORE_DIR="$tmp/core" "$tmp/venv/bin/pio" pkg install -g \
  -l bodmer/TFT_eSPI@2.5.43 -l bblanchon/ArduinoJson@7.2.1 -l knolleary/PubSubClient@2.8 \
  -l ricmoo/QRCode@0.0.1 -l bodmer/TJpg_Decoder@1.1.0 -l lvgl/lvgl@9.5.0
cp -R "$tmp/core/lib/." "$out/"
echo "libraries are in $out (temporary files: $tmp)"
