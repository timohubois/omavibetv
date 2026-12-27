#!/usr/bin/bash
# Developer-only build and tests. No upload target and no serial access.
set -euo pipefail
cd "$(dirname "$0")/.."
export PLATFORMIO_CORE_DIR="${XDG_CACHE_HOME:-$HOME/.cache}/omavibetv/platformio"
export PLATFORMIO_SETTING_ENABLE_TELEMETRY=no
export LC_ALL=C
out=build/firmware
mkdir -p "$out"
uv run --python 3.12 --no-project --with platformio==6.1.18 --with pillow==11.3.0 \
  pio run -d firmware -j 8
python firmware/tests/image.py firmware/.pio/build/smalltv/firmware.bin

flags=(-std=c++17 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -fno-omit-frame-pointer \
  -DARDUINOJSON_USE_DOUBLE=0 -Ifirmware/src -Ifirmware/.pio/build/smalltv/generated \
  -Ifirmware/.pio/libdeps/smalltv/ArduinoJson/src \
  )
sources=(firmware/src/{display,date,usb,http,remote,settings,views}.cpp)
for source in "${sources[@]}"; do
  g++ "${flags[@]}" -c "$source" -o "$out/${source##*/}.o"
done
for suite in host remote views profile ota; do
  exe=$suite
  [[ $suite != host ]] || exe=test
  g++ "${flags[@]}" "$out"/{display,date,usb,http,remote,settings,views}.cpp.o firmware/tests/"$suite.cpp" -lcrypto -o "$out/$exe"
  (cd "$out"; UBSAN_OPTIONS=halt_on_error=1 "./$exe")
done
