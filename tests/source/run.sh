#!/usr/bin/env bash
# Offline. Exercise the packager again inside its own clean extraction.
set -euo pipefail
umask 077
cd -P "$(dirname "$0")/../.."
archive=$(bash tools/package-source.sh)
out=${archive%/*}
root=omavibetv-$(jq -er .version manifest.json)
[[ $archive == "$PWD/build/packages/$root-source/$root-source.tar.gz" ]]
(cd "$out"; sha256sum --quiet -c SHA256SUMS)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
mkdir clean
tar -xzf "$archive" -C clean
cd clean
sha256sum --quiet -c "$out/FILES.sha256"
find . -type f -printf '%P\n' | LC_ALL=C sort | diff -u <(cut -c67- "$out/FILES.sha256") -
find . -mindepth 1 -printf '%P\n' > ../members
if grep -Eq '(^|/)([.]|build/|backups/|simulator/)|[.](bin|gz|zip|ovb|dump|map|elf|log|gif|webp|svg|ttf)$|/mini[^/]*[.]json$' ../members; then
  echo 'Unexpected source archive member' >&2; exit 1
fi
printf '%s\n' "$root"/images/{remote,settings}.png "$root"/preview.png | diff -u - <(grep -E '[.]png$' ../members | LC_ALL=C sort)
[[ -z $(find . ! -type d ! -type f -print -quit) ]]
cd "$root"
for path in LICENSE plugin/NOTICE README.md firmware/src/main.cpp \
            helper/CMakeLists.txt helper/src/stock_catalog.hpp helper/tests/usb-access.cpp plugin/{BarWidget,PluginUpdates,Service}.qml plugin/updates.sh firmware/src/ota.h tools/recovery.py \
            tools/relink.py tools/relink-stage.py firmware/web/index.html plugin/components/WorkspaceSettings.qml; do
  [[ -s $path ]]
done

# Different modes, mtimes and adjacent files (even matching source extensions)
# must have no effect. All decoys are synthetic and confined to this copy.
chmod +x tools/package-source.sh
touch -d @12345 LICENSE
mkdir -p simulator/prototypes firmware/.pio build/recovery backups
touch simulator/prototypes/controls.html firmware/.pio/firmware.bin backups/device.ovb \
  build/recovery/omavibetv-stock-1.0.50.zip mini-classic.json plugin/.env \
  helper/tests/private.cpp helper/src/private.cpp plugin/components/Private.qml tools/private.sh images/private.png \
  plugin/{omavibetv-helper,omavibetv.bin}
again=$(bash tools/package-source.sh)
cmp "$archive" "$again"
cmp "$out/FILES.sha256" "${again%/*}/FILES.sha256"
[[ $(bash tools/package-source.sh) == "$again" ]]
[[ $(find build/packages -mindepth 1 -maxdepth 1 | wc -l) == 1 ]]
[[ $(find "${again%/*}" -mindepth 1 | wc -l) == 3 ]]

reject() {
  if bash tools/package-source.sh > /dev/null 2>&1; then
    echo "Unexpectedly packaged $1" >&2; exit 1
  fi
}
cp images/remote.png original
printf x >> images/remote.png
reject 'unreviewed screenshot'
mv original images/remote.png
mv plugin/NOTICE original
reject 'missing notices'
mv original plugin/NOTICE
mv manifest.json original
jq '.version += "-preview.1"' original > manifest.json
reject 'non-numeric version'
jq 'del(.entryPoints.service)' original > manifest.json
reject 'missing service'
jq '.kinds = ["bar-widget"]' original > manifest.json
reject 'missing service kind'
mv original manifest.json
mv LICENSE original
reject 'missing license'
ln -s original LICENSE
reject 'symlink'
rm LICENSE
printf 'binary\0data' > LICENSE
reject 'binary replacement'
printf '%s%s\n' '-----BEGIN ' 'PRIVATE KEY-----' > LICENSE
reject 'private key marker'
printf 'data:image/webp;base64,%032d\n' 0 > LICENSE
reject 'inline artwork'
mv original LICENSE
mv helper/tests elsewhere
ln -s elsewhere helper/tests
reject 'linked parent directory'
echo 'Source archive: clean extraction, reproducible repack and exclusion checks passed.'
