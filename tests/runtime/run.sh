#!/usr/bin/env bash
# Offline package-runtime smoke test, not a booted Omarchy installation.
set -euo pipefail
[[ $(id -u) != 0 ]]
archive=$(realpath "${1:?pass the private archive produced by tools/package-local.sh}")
cd "$(dirname "$0")/../.."
mkdir -p build
work=$(mktemp -d "$PWD/build/runtime.XXXXXXXX")
# The outer directory stays private. The container's unprivileged user needs
# to traverse its root and read /test even when the caller uses umask 077.
umask 022
pod=(podman --root "$work/storage" --runroot "$work/run" --storage-driver=vfs)
trap '"${pod[@]}" unshare rm -rf -- "$work/os" && rm -rf -- "$work"' EXIT
mkdir -p "$work"/{db/local,db/sync,work,os}
cp /var/lib/pacman/sync/*.db "$work/db/sync/"
cp tests/runtime/desk.sh "$work/work/"
install -m 0644 "$archive" "$work/work/package.tar.gz"
# Optional: exercise the native installer against the committed checkout.
# Export just HEAD, without the working tree, user configuration or remote URLs.
if [[ ${TV_TEST_GIT:-0} == 1 ]]; then
  git clone --bare --quiet --depth=1 --no-tags "file://$PWD" "$work/work/omavibetv.git"
  git -C "$work/work/omavibetv.git" remote remove origin
fi
# Optional local test input, outside the unpacked plugin and archive.
if [[ -n ${2:-} ]]; then install -m 0644 "$2" "$work/work/reference.zip"; fi
# Empty installed database. Resolve only, without modifying packages or refreshing host databases.
pacman --dbpath "$work/db" --noconfirm -Sp --print-format '%n %v %f %h' \
  noto-fonts ttf-jetbrains-mono-nerd-basic base omarchy networkmanager avahi nss-mdns qt6-svg \
  qt6-wayland qt6-imageformats unzip ripgrep socat grim inetutils wl-clipboard slurp bat eza fd gum dbus sway > "$work/plan"
(cd /var/cache/pacman/pkg; awk '{print $4 "  " $3}' "$work/plan" | sha256sum --quiet -c -)
wc -l "$work/plan"
cp "$work/plan" build/runtime-packages.txt
"${pod[@]}" unshare bash -eu -c '
  cd "$1/os"
  while read -r name version filename hash; do
    bsdtar -xpf "/var/cache/pacman/pkg/$filename" --no-same-owner --no-acls --no-xattrs --no-fflags --exclude ".*"
  done < ../plan
  mkdir -p tmp dev run proc sys etc home var/tmp var/cache var/lib/dbus
  tr -d - </proc/sys/kernel/random/uuid >etc/machine-id
  echo tester:x:1010:1010:Test:/home/tester:/bin/bash >>etc/passwd
  echo tester:x:1010: >>etc/group
' _ "$work"
"${pod[@]}" run --rm --init --pull=never --network=none --http-proxy=false --cap-drop=ALL \
  --security-opt=no-new-privileges --user=1010:1010 --read-only --tmpfs /home:rw,exec,mode=1777 \
  --tmpfs /tmp:rw,exec,mode=1777 --env HOME=/home/tester --env XDG_RUNTIME_DIR=/home/tester/run \
  --env QT_QUICK_BACKEND=software --env LANG=C.UTF-8 -v "$work/work:/test:ro" --rootfs "$work/os" \
  timeout 150 bash /test/desk.sh
