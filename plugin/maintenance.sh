#!/usr/bin/bash
# The shell owns the popup, not the lifetime of a flash operation. A single
# session log lets every bar instance follow the same job after a UI reload.
set -eu
umask 077
cd -- "$(dirname -- "$0")"
helper=./omavibetv-helper
recovery=${XDG_STATE_HOME:-$HOME/.local/state}/omavibetv/recovery
image=./omavibetv.bin
runtime=${XDG_RUNTIME_DIR:?}/omavibetv
[[ -d $runtime ]] || mkdir -p -- "$runtime"
log=$runtime/restore.jsonl
# A detached job can outlive a plugin update. Keep its original lock and
# log together for the rest of that login, including after dismissal.
if [[ -e $runtime-restore.jsonl.lock || -e $runtime-restore.jsonl ]]; then
  log=$runtime-restore.jsonl
fi

fail() { printf '{"event":"error","code":"%s"}\n' "$1"; exit 1; }
port() { [[ $1 =~ ^/dev/ttyUSB[0-9]{1,5}$ ]] || fail invalid_port; }

select_package() {
  local LC_ALL=C
  if [[ $1 == 1.0.50 || $1 == 1.0.58 ]]; then
    # The helper requires an existing receipt for these older archives.
    [[ ${3:-} != install ]] || fail package_unavailable
  else
    [[ $1 =~ ^([a-f0-9]{32})-[a-f0-9]{64}-([A-Za-z0-9][A-Za-z0-9._+-]{0,31})$ &&
       ${BASH_REMATCH[2]} == *[0-9]* && $1 != *..* ]] || fail package_unavailable
    [[ -z ${2:-} || ${BASH_REMATCH[1]} == "$2" ]] || fail wrong_device
  fi
  package="$recovery/omavibetv-stock-$1.zip"
}

# Use Omarchy's own alias and fallback resolution. Only pass resolved RGB values
# and the clock convention, never the theme file or shell settings.
profile() {
  local format key value bg='' fg='' bright='' accent='' red='' hours=24
  format=$(timeout 3 omarchy bar get omarchy.clock format 2>/dev/null || true)
  export OMAVIBETV_CLOCK="$format"
  # Ignore quoted literals. Qt's AM/PM marker changes h, not explicit HH.
  format=$(printf '%s' "$format" | sed "s/'[^']*'//g")
  [[ $format == *h* && $format =~ [aA] ]] && hours=12
  while IFS=$'\t' read -r key value; do
    [[ $value =~ ^#[0-9A-Fa-f]{6}$ ]] || continue
    case $key in
      background) bg=$value ;;
      foreground) fg=$value ;;
      bright_foreground) bright=$value ;;
      accent) accent=$value ;;
      red) red=$value ;;
    esac
  done < <(timeout 3 omarchy theme color --all)
  [[ $bg && $fg && $bright && $accent ]] || return 1
  OMAVIBETV_FONT=$(timeout 2 omarchy font current 2>/dev/null || true)
  # The running shell resolves bar.active, including shell.toml overrides.
  [[ ${OMAVIBETV_URGENT:-} =~ ^#[0-9A-Fa-f]{6}$ ]] || OMAVIBETV_URGENT=$red
  export OMAVIBETV_FONT OMAVIBETV_URGENT
  sync=(--sync "$hours" "$bg" "$fg" "$bright" "$accent")
}

# Run once before startup recall, never on a Settings availability check.
prepare_state() {
  local state=${XDG_STATE_HOME:-$HOME/.local/state} cache=${XDG_CACHE_HOME:-$HOME/.cache}/omavibetv
  local dir=$state/omavibetv file id tmp
  local -a legacy=()
  if [[ $cache == /* && ! -L $cache && -O $cache && -f $cache/weather.json && ! -L $cache/weather.json && -O $cache/weather.json ]]; then
    rm -f -- "$cache/weather.json" || :
    rmdir --ignore-fail-on-non-empty -- "$cache" || :
  fi
  for file in "$runtime"-sync-*.json; do
    [[ ${file##*/} =~ ^omavibetv-sync-([0-9a-f]{32})\.json$ && -f $file && ! -L $file ]] || continue
    mv -nT -- "$file" "$runtime/sync-${BASH_REMATCH[1]}.json" || :
  done

  [[ $state == /* && ! -L $dir ]] || fail unsafe_state
  mkdir -p -- "$dir"
  [[ -O $dir && ! -L $dir/sharing.json ]] || fail unsafe_state
  if [[ -e $dir/sharing.json ]]; then
    [[ -f $dir/sharing.json && -O $dir/sharing.json ]] || fail unsafe_state
    return 0
  fi
  # Only import into a new store. A stale copy must not restore revoked grants.
  for file in "$state"/omavibetv-sharing-*.json; do
    [[ ${file##*/} =~ ^omavibetv-sharing-([0-9a-f]{32})\.json$ && -f $file && ! -L $file && -O $file ]] || continue
    id=${BASH_REMATCH[1]}
    if jq -es --arg id "$id" 'length == 1 and (.[0] | . == {} or (.device == $id and (.shared | type == "array")))' "$file" >/dev/null 2>&1; then
      legacy+=("$file")
    fi
  done
  (( ${#legacy[@]} )) || return 0
  tmp=$(mktemp "$dir/.sharing.XXXXXXXX")
  if jq -cs 'map(select(.device) | {key:.device,value:.}) | from_entries' "${legacy[@]}" >"$tmp" &&
     mv -nT -- "$tmp" "$dir/sharing.json" && [[ ! -e $tmp ]]; then
    rm -f -- "${legacy[@]}"
  else
    rm -f -- "$tmp"
    fail migration_failed
  fi
}

exec 9>"$log.lock"
case ${1:-} in
  startup)
    prepare_state
    exec timeout 10 "$helper" vault-status ;;
  scan)
    if flock -n 9; then active=false; else active=true; fi
    if [[ -f $log ]]; then
      head -c 32768 -- "$log" | awk 'length && /}$/ {print}'
      printf '{"event":"status","active":%s}\n' "$active"
      exit 0
    fi
    [[ -x $helper ]] || fail missing_helper
    exec "$helper" detect ;;
  dismiss)
    flock -n 9 || fail port_busy
    [[ ${2:-} =~ ^[0-9a-f-]{36}$ ]] || fail invalid_job
    read -r first < "$log"
    [[ $first == "{\"event\":\"job\",\"id\":\"$2\","* ]] || fail invalid_job
    rm -- "$log" ;;
  authorize)
    [[ $# == 4 && $4 == --confirm-access ]] || fail confirmation_required
    port "$2"
    [[ $3 =~ ^[1-9][0-9]{0,19}$ ]] || fail usb_changed
    flock -n 9 && [[ ! -e $log ]] || fail port_busy
    # Label the native authentication dialog. The helper independently pins
    # the node and builds its own fixed command and real UID, never this text.
    timeout 2 omarchy-shell -q omarchy.polkit expect \
      "/usr/bin/setfacl -n -m u:$UID:rw -- /proc/self/fd/0" \
      "OmaVibeTV: allow USB access to $2 until unplugged" >/dev/null 2>&1 || :
    exec "$helper" "$@" ;;
  info)
    port "$2"
    flock -n 9 && [[ ! -e $log ]] || fail port_busy
    profile || sync=()
    exec "$helper" info "$2" "${sync[@]}" ;;
  pair|discover|challenge|vault-status|remember|recall|forget-token)
    exec timeout 10 "$helper" "$@" ;;
  invite|forget-wifi|wifi-on)
    if [[ $1 == wifi-on ]]; then
      [[ $# == 4 && $4 == --confirm-wifi-on ]] || fail confirmation_required
      [[ $3 =~ ^[a-f0-9]{32}$ ]] || fail invalid_device_id
    fi
    port "$2"
    flock -n 9 && [[ ! -e $log ]] || fail port_busy
    exec "$helper" "$@" ;;
  preview)
    OMAVIBETV_CLOCK=$(timeout 2 omarchy bar get omarchy.clock format 2>/dev/null || true)
    export OMAVIBETV_CLOCK
    exec timeout 3 "$helper" preview ;;
  ota-code|ota)
    flock -n 9 && [[ ! -e $log ]] || fail port_busy
    if [[ $1 == ota-code ]]; then
      [[ $# == 5 ]] || fail usage
      exec "$helper" "$@" "$image"
    fi
    [[ $# == 6 && $6 == --confirm-ota ]] || fail confirmation_required
    exec systemd-inhibit --what=sleep:idle --mode=block --why="Updating VibeTV over Wi-Fi" \
      "$helper" "${@:1:5}" "$image" "$6" ;;
  lan)
    [[ $# == 4 ]] || fail usage
    # Keep the collector at the PID owned by Service.qml. A timeout wrapper
    # could be killed during unload before forwarding termination.
    if [[ $4 == profile ]]; then
      profile || fail invalid_profile
      exec "$helper" lan "$2" "$3" "${sync[@]}"
    fi
    if [[ $4 == \{* ]]; then
      # Match the parsed operation, including reordered or escaped JSON.
      wifi_action=$(jq -r '.op == "wifiOff" or .op == "forgetNetwork"' 2>/dev/null <<< "$4") || fail command_rejected
      if [[ $wifi_action == true ]]; then
        flock -n 9 && [[ ! -e $log ]] || fail port_busy
      fi
    fi
    exec "$helper" lan "$2" "$3" "$4" ;;
  wifi|sync)
    if [[ $1 == wifi ]]; then
      [[ $# == 5 && $5 == --save-current-wifi ]] || fail confirmation_required
    else
      [[ $# == 4 ]] || fail usage
    fi
    port "$2"
    [[ $3 =~ ^[a-f0-9]{32}$ ]] || fail invalid_device_id
    [[ $4 =~ ^([5-9]|[1-9][0-9]|100)$ ]] || fail invalid_brightness
    flock -n 9 && [[ ! -e $log ]] || fail port_busy
    profile || fail invalid_profile
    if [[ $1 == wifi ]]; then
      exec "$helper" wifi "$2" "$3" "$4" --save-current-wifi "${sync[@]}"
    fi
    exec "$helper" sync "$2" "$3" "$4" "${sync[@]}" ;;
  prepare)
    [[ $# == 4 && $4 == --confirm-prepare ]] || fail confirmation_required
    port "$2"
    [[ $3 =~ ^[a-f0-9]{32}$ ]] || fail invalid_device_id
    flock -n 9 && [[ ! -e $log ]] || fail port_busy
    exec "$helper" "$@" ;;
  rehearse|test-install)
    [[ $# == 2 ]] || fail package_unavailable
    select_package "$2"
    if [[ $1 == rehearse ]]; then exec "$helper" simulate-restore "$package"; fi
    exec "$helper" simulate-install "$package" "$image" ;;
  install|upgrade|reinstall|restore|resume-restore)
    [[ $# == 5 ]] || fail confirmation_required
    select_package "$5" "$3" "$1"
    if [[ $1 == install || $1 == upgrade || $1 == reinstall ]]; then
      [[ $4 == "--confirm-$1" ]] || fail confirmation_required
      [[ -f $image ]] || fail unapproved_image
      profile || fail invalid_profile
      args=("$1" "$2" "$package" "$image" "$3" "$4" "${sync[@]}")
    else
      [[ $4 == --confirm-erase ]] || fail confirmation_required
      args=("$1" "$2" "$package" "$3" "$4")
    fi
    port "$2"
    [[ $3 =~ ^[a-f0-9]{32}$ ]] || fail invalid_device_id
    [[ -x $helper && -f $package ]] || fail package_unavailable
    flock -n 9 && [[ ! -e $log ]] || fail port_busy
    read -r id < /proc/sys/kernel/random/uuid
    printf '{"event":"job","id":"%s","operation":"%s","device":"%s","recoveryKey":"%s"}\n' "$id" "$1" "$3" "$5" > "$log"
    # setsid inherits the flock. No pipe to Quickshell, no recurring service.
    # The helper rechecks package, board and identity before any erase.
    exec setsid -f /usr/bin/bash -c '
      systemd-inhibit --what=sleep:idle --mode=block --why="Programming VibeTV firmware" "$@"
      printf "{\"event\":\"exit\",\"code\":%d}\n" "$?"
    ' omavibetv "$helper" "${args[@]}" </dev/null >> "$log" 2>/dev/null ;;
  *) fail usage ;;
esac
