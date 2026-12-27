#!/usr/bin/env bash
# Build a local installer without uploading or installing it. No vendor recovery files belong in the payload.
set -euo pipefail
umask 077
cd -P "$(dirname "$0")/.."
source tools/package-common.sh
prepare_package x86_64
stage=$out/omavibetv
cmake --install build/install --prefix "$stage"
cmp manifest.json "$stage/manifest.json"
runtime=$stage/plugin
[[ -z $(find "$stage" ! -type f ! -type d -print -quit) ]]
for file in "${plugin_files[@]}"; do cmp "plugin/$file" "$runtime/$file"; done
cmp build/install/omavibetv-helper "$runtime/omavibetv-helper"
image=$runtime/omavibetv.bin
cmp firmware/.pio/build/smalltv/firmware.bin "$image"
# A build can be well-formed but still not accepted by the installer. Check
# the approved target even when no private recovery fixture is available.
pin=$(awk -F'"' '/^const std::string_view omaSha256 =$/ {getline; print $2}' helper/src/stock_pins.cpp)
[[ $pin =~ ^[0-9a-f]{64}$ ]]
if ! printf '%s  %s\n' "$pin" "$image" | sha256sum --quiet -c -; then
  echo 'Unapproved firmware image' >&2
  exit 1
fi
grep -Fxq "const omaSha256 = '$pin'" "$runtime/Protocol.js"
grep -Fxq "constexpr size_t omaSize = $(stat -c %s "$image");" helper/src/maintenance.hpp
grep -aFq "$pin" "$runtime/omavibetv-helper"
omarchy plugin validate "$stage"
cmp LICENSE "$stage/LICENSE"
[[ $(find "$stage" -type f | wc -l) == $((${#plugin_files[@]} + 4)) ]]
[[ -z $(find "$stage" -iname '*.zip' -print -quit) ]]
# Never obtain stock firmware as a packaging dependency. Simulations using a
# stock fixture are separate CTests; this checks a fresh owner.
mkdir "$out/home" "$out/run"
env -i PATH=/usr/bin HOME="$out/home" XDG_RUNTIME_DIR="$out/run" bash "$runtime/maintenance.sh" scan |
  jq -se 'last | .event=="complete" and .usbRestore and .usbInstall and .recoveryReady==false
    and .recoveryKeys==[] and .recoveryByDevice=={}'
printf 'Local installer: '
finish_package omavibetv
