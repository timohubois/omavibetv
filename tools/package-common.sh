# Sourced by the two local packagers from the repository root.
export LC_ALL=C
unset TAR_OPTIONS GZIP
version=$(jq -ser 'select(length==1) | .[0] | select(.id=="omavibetv" and .entryPoints.barWidget=="plugin/BarWidget.qml"
  and .entryPoints.service=="plugin/Service.qml" and (.kinds | contains(["bar-widget","service"]))) |
  .version | select(test("^[0-9]+[.][0-9]+[.][0-9]+\\z"))' manifest.json)
plugin_files=(
  {BarWidget,DisplayPreview,Maintenance,MaintenancePanel,PanelContent,PluginUpdates,Remembered,Service}.qml
  components/{Controls,DeviceStatus,DisplayControls,MaintenanceActions,Pairing,SettingsPage,UpdatesPage,WebRemote,WorkspaceSettings}.qml
  Protocol.js Themes.js i18n/en.json maintenance.sh updates.sh qmldir NOTICE
)

# Keep only the last verified output of each kind and version. Staging and
# verification never write into the separate, manually promoted release.
prepare_package() {
  name=omavibetv-$version-$1
  for dir in build build/packages; do
    [[ ! -L $dir ]] || { echo "Refusing linked output directory: $dir" >&2; exit 1; }
    mkdir -p "$dir"
  done
  destination=$PWD/build/packages/$name
  out=$(mktemp -d "$PWD/build/packages/.$name.XXXXXXXX")
  trap 'rm -rf -- "$out"' EXIT
}

finish_package() {
  local root=$1 archive=$name.tar.gz
  cd "$out"
  find "$root" -type d -exec chmod 755 {} +
  find "$root" -type f -exec chmod 644 {} +
  if [[ $root == omavibetv ]]; then chmod 755 "$root/plugin/omavibetv-helper"; fi
  find "$root" -type f -print0 | sort -z | xargs -0 sha256sum > FILES.sha256
  tar --format=gnu --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner -cf - "$root" | gzip -n > "$archive"
  mkdir unpacked
  tar -xzf "$archive" -C unpacked
  (cd unpacked; sha256sum --quiet -c ../FILES.sha256)
  diff -r "$root" "unpacked/$root"
  sha256sum "$archive" FILES.sha256 > SHA256SUMS

  # Serialize writers. Replace only our three files, checksums last.
  [[ ! -L $destination ]]
  mkdir -p "$destination"
  (
    flock -x 9
    for file in "$archive" FILES.sha256 SHA256SUMS; do
      mv -fT "$file" "$destination/$file"
    done
  ) 9<"$destination"
  printf '%s/%s\n' "$destination" "$archive"
}
