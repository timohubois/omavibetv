#!/usr/bin/bash
# Exercise the real Quickshell controller and launcher without linking, copying
# or invoking a serial helper. Keep all recovery state inside a private fixture.
set -euo pipefail
# Model the private state created by maintenance.sh, even under umask 022.
umask 077
trap 'echo "Failed at line $LINENO" >&2' ERR
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
export XDG_RUNTIME_DIR="$work" XDG_STATE_HOME="$work/state"
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
export HOME="$work/home" XDG_CONFIG_HOME="$work/config" XDG_CACHE_HOME="$work/cache" XDG_DATA_HOME="$work/data"
unset WAYLAND_DISPLAY DISPLAY DBUS_SESSION_BUS_ADDRESS HYPRLAND_INSTANCE_SIGNATURE
mkdir -p "$work/ui/plugin" "$work/bin" "$HOME" "$XDG_STATE_HOME"
theme=${TV_TEST_THEME:-tokyo-night}
mkdir -p "$HOME/.local/state/omarchy/current/theme" "$HOME/.local/state/omarchy/settings"
cp "/usr/share/omarchy/themes/$theme/colors.toml" "$HOME/.local/state/omarchy/current/theme/"
# A shell override takes priority over the red token from colors.toml.
printf '[bar]\nactive = "#e84962"\n' > "$HOME/.local/state/omarchy/current/theme/shell.toml"
printf '%s' "$theme" > "$HOME/.local/state/omarchy/current/theme.name"
cp tests/plugin/{shell.qml,live.qml,live.py} "$work/ui/"
cp -r plugin/{*.qml,components,qmldir,*.js,maintenance.sh,updates.sh,i18n} "$work/ui/plugin/"
ln -s /usr/share/omarchy/shell/{Ui,Commons,plugins,services} "$work/ui/"
cd "$work/ui/plugin"
touch omavibetv.bin
export PATH="$work/bin:$PATH"
cat > "$work/bin/systemd-inhibit" <<'SH'
#!/usr/bin/bash
shift 3
exec "$@"
SH
cat > "$work/bin/omarchy-shell" <<'SH'
#!/usr/bin/bash
[[ $* == "-q omarchy.polkit expect /usr/bin/setfacl -n -m u:$UID:rw -- /proc/self/fd/0 OmaVibeTV: allow USB access to /dev/ttyUSB7 until unplugged" ]] || exit 1
echo prompt >> "$XDG_RUNTIME_DIR/calls"
SH
cat > "$work/bin/omarchy" <<'SH'
#!/usr/bin/bash
case $* in
  'plugin update omavibetv --yes')
    [[ $TV_LIVE_TEST == git-update ]] || exit 1
    echo install >> "$XDG_RUNTIME_DIR/plugin-actions"
    exec git -C "$HOME/.config/omarchy/plugins/omavibetv" pull --ff-only ;;
  'bar get omarchy.clock format') echo 'dddd h:mm AP' ;;
  'font current') echo 'Adwaita Mono' ;;
  'theme color --all') printf 'accent\t#7aa2f7\nred\t#f7768e\nforeground\t#a9b1d6\nbackground\t#1a1b26\nbright_foreground\t#c0caf5\n' ;;
  *) exit 1 ;;
esac
SH
cat > omavibetv-helper <<'SH'
#!/usr/bin/bash
set -eu
if [[ $1 == preview && -n ${TV_PREVIEW_HELPER:-} ]]; then exec "$TV_PREVIEW_HELPER" preview; fi
echo "$1" >> "$XDG_RUNTIME_DIR/calls"
if [[ -n ${TV_LIVE_TEST:-} ]]; then exec python ../live.py "$@"; fi
id=0123456789abcdef0123456789abcdef
recovery="$XDG_STATE_HOME/omavibetv/recovery"
key=$TV_KEY
# Exercise a previously installed TV with a legacy receipt after first install.
[[ -e installed ]] && key=$TV_RECEIPT
package="$recovery/omavibetv-stock-$key.zip"
custom=e6a7be5289674969aa9f839f588c7b05fc0b9d1fc139d970acb79633339a95c3
profile='--sync 12 #1a1b26 #a9b1d6 #c0caf5 #7aa2f7'
case $1 in
  vault-status)
    echo '{"event":"complete","available":true,"saved":false}' ;;
  remember)
    [[ $2 == "$id" && $3 == 192.168.1.50 && $4 == --confirm-save ]]
    read -r secret
    [[ $secret == "$custom" && $* != *"$secret"* ]]
    echo '{"event":"error","code":"vault_unavailable"}'
    exit 1 ;;
  detect)
    ports='["/dev/ttyUSB7"]'
    [[ -e unplugged ]] && ports='[]'
    pending='[]'
    [[ -e pending ]] && pending="[\"$id\"]"
    recoverable='[]'
    [[ -e installed ]] && recoverable="[\"$id\"]"
    keys="[\"$TV_OTHER\"]"
    [[ -f $package ]] && keys="[\"$TV_OTHER\",\"$key\"]"
    receipts='{}'
    [[ -e installed || -e pending ]] && receipts="{\"$id\":\"$key\"}"
    access='{}'
    [[ -e unplugged || -e allowed ]] || access='{"/dev/ttyUSB7":"123"}'
    # Simulate hotplug after the first scan, not during shell startup.
    rm -f unplugged
    echo "{\"event\":\"complete\",\"candidates\":$ports,\"usbAccess\":$access,\"usbRestore\":true,\"usbInstall\":true,\"pending\":$pending,\"recoverable\":$recoverable,\"recoveryReady\":true,\"recoveryKeys\":$keys,\"recoveryByDevice\":$receipts}" ;;
  authorize)
    [[ $* == "authorize /dev/ttyUSB7 123 --confirm-access" ]]
    if [[ ! -e cancelled ]]; then
      touch cancelled
      echo '{"event":"error","code":"usb_access_cancelled"}'
      exit 1
    elif [[ ! -e denied ]]; then
      touch denied
      echo '{"event":"error","code":"usb_access_failed"}'
      exit 1
    fi
    touch allowed
    echo '{"event":"complete","operation":"authorize","port":"/dev/ttyUSB7","inode":"123"}' ;;
  prepare)
    [[ $* == "prepare /dev/ttyUSB7 $id --confirm-prepare" && ! -e $package ]]
    mkdir -p "$recovery"
    if [[ ! -e $recovery/mini-classic.json ]]; then
      touch "$recovery/mini-classic.json" # Simulate the owner supplying the default theme for retry.
      echo '{"event":"error","code":"stock_assets_unavailable"}'
      exit 1
    fi
    touch "$package"
    printf '{"event":"complete","operation":"prepare","device":"%s","firmware":"%s","recoveryReady":true,"recoveryKey":"%s"}\n' "$id" "$TV_STOCK" "$key" ;;
  info)
    [[ $2 == /dev/ttyUSB7 && ${*:3} == "$profile" && $OMAVIBETV_FONT == "Adwaita Mono" && $OMAVIBETV_URGENT == "#e84962" ]]
    if [[ -e installed && ! -e upgraded ]]; then
      printf '{"event":"complete","product":"omavibetv","device":"%s","board":"esp8266-smalltv-st7789","firmware":"0.9.5-dev","flashBytes":4194304,"applicationSha256":"%s","synced":true,"brightness":20,"freeHeap":40000}\n' "$id" "e866bc83737dc6e8dbba9483095b32da810b7f181562c3e8fbfdce78ede21b66"
      exit
    fi
    if [[ -e installed ]]; then
      printf '{"event":"complete","product":"omavibetv","device":"%s","board":"esp8266-smalltv-st7789","firmware":"1.0.0","flashBytes":4194304,"applicationSha256":"%s","synced":true,"brightness":20,"freeHeap":40000}\n' "$id" "$custom"
      exit
    fi
    printf '{"event":"complete","stock":true,"device":"%s","firmware":"%s","board":"esp8266-smalltv-st7789","flashBytes":4194304,"applicationSha256":"%s","recoveryKey":"%s"}\n' "$id" "$TV_STOCK" "$TV_HASH" "$key" ;;
  wifi)
    [[ $2 == /dev/ttyUSB7 && $3 == "$id" && $4 == 47 && $5 == --save-current-wifi && ${*:6} == "$profile" ]]
    printf '{"event":"complete","device":"%s","ip":"192.168.1.50","brightness":47,"token":"%s","wifiSaved":true}\n' "$id" "$custom" ;;
  lan)
    [[ $2 == "$id" && $3 == 192.168.1.50 ]]
    read -r secret
    [[ $secret == "$custom" && $* != *"$secret"* ]]
    if [[ $4 == 60 ]]; then exit 1; fi
    if [[ ${*:4} == "$profile" ]]; then level=47
    elif [[ $4 == status ]]; then level=55
    else level=$4; fi
    printf '{"event":"complete","device":"%s","ip":"192.168.1.50","brightness":%s}\n' "$id" "$level" ;;
  sync)
    [[ $2 == /dev/ttyUSB7 && $3 == "$id" && $4 == 47 && ${*:5} == "$profile" ]]
    [[ -e installed ]]
    if [[ ! -e tested-swap ]]; then
      touch tested-swap
      echo '{"event":"error","code":"wrong_device"}'
      exit 1
    fi
    printf '{"event":"complete","product":"omavibetv","device":"%s","board":"esp8266-smalltv-st7789","firmware":"1.0.0","flashBytes":4194304,"applicationSha256":"%s","synced":true,"brightness":47,"freeHeap":40000}\n' "$id" "$custom" ;;
  simulate-restore)
    [[ $2 == "$package" && -f $2 ]]
    printf '{"event":"complete","simulated":true,"operation":"simulate-restore","verifiedBytes":4194304,"firmware":"%s","recoveryKey":"%s"}\n' "$TV_STOCK" "$key" ;;
  simulate-install)
    [[ $2 == "$package" && -f $2 && -f $3 ]]
    printf '{"event":"complete","simulated":true,"operation":"simulate-install","firmware":"1.0.0","applicationSha256":"%s","verifiedBytes":4194304,"recovered":"%s","recoveryKey":"%s"}\n' "$custom" "$TV_STOCK" "$key" ;;
  reinstall)
    [[ $2 == /dev/ttyUSB7 && $3 == "$package" && -f $3 && -f $4 && $5 == "$id" && $6 == --confirm-reinstall && ${*:7} == "$profile" ]]
    printf '{"event":"complete","device":"%s","simulated":false,"operation":"reinstall","recoveryKey":"%s","firmware":"1.0.0","applicationSha256":"%s","verifiedBytes":4194304,"synced":true}\n' "$id" "$key" "$custom" ;;
  upgrade)
    [[ $2 == /dev/ttyUSB7 && $3 == "$package" && -f $3 && -f $4 && $5 == "$id" && $6 == --confirm-upgrade && ${*:7} == "$profile" ]]
    touch upgraded
    printf '{"event":"complete","device":"%s","simulated":false,"operation":"upgrade","recoveryKey":"%s","firmware":"1.0.0","applicationSha256":"%s","verifiedBytes":4194304,"synced":true}\n' "$id" "$key" "$custom" ;;
  install)
    [[ $2 == /dev/ttyUSB7 && $3 == "$package" && -f $3 && -f $4 && $5 == "$id" && $6 == --confirm-install && ${*:7} == "$profile" ]]
    touch installed
    printf '{"event":"complete","device":"%s","simulated":false,"operation":"install","recoveryKey":"%s","firmware":"1.0.0","applicationSha256":"%s","verifiedBytes":4194304,"synced":false}\n' "$id" "$key" "$custom" ;;
  restore|resume-restore)
    [[ $2 == /dev/ttyUSB7 && $3 == "$package" && -f $3 && $4 == "$id" && $5 == --confirm-erase ]]
    echo '{"event":"restore","phase":"filesystem","bytes":4096,"total":2072576}'
    if [[ $1 == restore ]]; then
      touch pending
      sleep 2
      echo '{"event":"error","code":"flash_write_failed"}'
      exit 1
    fi
    rm -f pending installed
    printf '{"event":"complete","device":"%s","operation":"resume-restore","firmware":"%s","simulated":false,"verifiedBytes":4194304,"recoveryKey":"%s"}\n' "$id" "$TV_STOCK" "$key" ;;
  *) exit 2 ;;
esac
SH
chmod +x omavibetv-helper "$work/bin/systemd-inhibit" "$work/bin/omarchy" "$work/bin/omarchy-shell"
if bash maintenance.sh authorize /dev/ttyUSB7 123 > "$work/rejection"; then exit 1; fi
grep -q confirmation_required "$work/rejection"
if bash maintenance.sh authorize /dev/sda 123 --confirm-access > "$work/rejection"; then exit 1; fi
grep -q invalid_port "$work/rejection"
if bash maintenance.sh authorize /dev/ttyUSB7 -1 --confirm-access > "$work/rejection"; then exit 1; fi
grep -q usb_changed "$work/rejection"
if bash maintenance.sh prepare /dev/ttyUSB7 0123456789abcdef0123456789abcdef > "$work/rejection"; then exit 1; fi
grep -q confirmation_required "$work/rejection"
if bash maintenance.sh install /dev/ttyUSB7 bad --confirm-erase > "$work/rejection"; then exit 1; fi
grep -q confirmation_required "$work/rejection"
if bash maintenance.sh restore /dev/ttyUSB7 bad > "$work/rejection"; then exit 1; fi
grep -q confirmation_required "$work/rejection"
if bash maintenance.sh sync /dev/ttyUSB7 0123456789abcdef0123456789abcdef 0 > "$work/rejection"; then exit 1; fi
grep -q invalid_brightness "$work/rejection"
if bash maintenance.sh wifi /dev/ttyUSB7 0123456789abcdef0123456789abcdef 50 > "$work/rejection"; then exit 1; fi
grep -q confirmation_required "$work/rejection"
if bash maintenance.sh restore /dev/ttyUSB7 0123456789abcdef0123456789abcdef --confirm-erase > "$work/rejection"; then exit 1; fi
grep -q confirmation_required "$work/rejection"
unit=0123456789abcdef0123456789abcdef
other=99999999999999999999999999999999
export TV_HASH=$(printf 'a%.0s' {1..64})
prefix="$unit-$TV_HASH"
for bad in 1.0.51 ../1.0.50 '' "$prefix-" "$prefix-usb" "$prefix-.." "$prefix-a..1" "$prefix-+1" "$prefix-1 " "$prefix-a/b" \
           "$prefix-ä" "$prefix-1"$'\n' "$prefix-123456789012345678901234567890123" "$unit-${TV_HASH^^}-1"; do
  if bash maintenance.sh rehearse "$bad" > "$work/rejection"; then exit 1; fi
  grep -q package_unavailable "$work/rejection"
done
if bash maintenance.sh install /dev/ttyUSB7 "$unit" --confirm-install 1.0.50 > "$work/rejection"; then exit 1; fi
grep -q package_unavailable "$work/rejection"
if bash maintenance.sh restore /dev/ttyUSB7 "$other" --confirm-erase "$prefix-1" > "$work/rejection"; then exit 1; fi
grep -q wrong_device "$work/rejection"
[[ ! -e $work/calls ]]
recovery="$XDG_STATE_HOME/omavibetv/recovery"
mkdir -p "$recovery"
touch "$recovery/omavibetv-stock-1.0.50.zip"
for op in rehearse test-install; do
  if bash maintenance.sh "$op" > "$work/rejection"; then exit 1; fi
  grep -q package_unavailable "$work/rejection"
done

# Even a verified backup with the same version and device cannot substitute
# for a different application. Include collisions with both custom labels.
export TV_STOCK TV_OTHER TV_KEY TV_RECEIPT
for TV_STOCK in 0.9.5-dev 1.0.0 1.0.55 v2.4_1+rc-2 1.0.50; do
  TV_KEY="$prefix-$TV_STOCK"
  TV_OTHER="$unit-${TV_HASH//a/b}-$TV_STOCK"
  TV_RECEIPT=$TV_KEY
  [[ $TV_STOCK == 1.0.50 ]] && TV_RECEIPT=$TV_STOCK
  touch "$recovery/omavibetv-stock-$TV_OTHER.zip"
  rm -f "$recovery/omavibetv-stock-$TV_KEY.zip" "$recovery/mini-classic.json" cancelled denied allowed tested-swap upgraded
  : > "$work/calls"
  touch unplugged
  timeout 45 quickshell -p "$work/ui" --no-color > "$work/test.log" 2>&1 || { tail -30 "$work/test.log"; exit 1; }
  grep 'PASS' "$work/test.log" || { tail -30 "$work/test.log"; exit 1; }
  if grep -E '(WARN|ERROR).*(/plugin/|shell.qml:)' "$work/test.log"; then exit 1; fi
  # A failed USB pairing save must leave the live connection usable.
  [[ $(grep -cx remember "$work/calls") == 1 ]]
  [[ $(grep -vE '^(detect|discover|vault-status|remember)$' "$work/calls") == $'prompt\nauthorize\nprompt\nauthorize\nprompt\nauthorize\ninfo\nprepare\ninfo\nprepare\nsimulate-restore\ninfo\nsimulate-restore\nrestore\nsimulate-restore\nsimulate-restore\nsimulate-restore\nresume-restore\ninfo\nsimulate-restore\nsimulate-install\ninfo\nsimulate-restore\nsimulate-install\nsimulate-restore\nsimulate-install\ninstall\nsync\nsync\nwifi\nlan\nlan\nlan\nlan\nlan\ninfo\nsimulate-restore\nsimulate-restore\nsimulate-install\nsimulate-restore\nsimulate-install\nupgrade\ninfo\nsimulate-restore\nsimulate-install\nreinstall\nsimulate-restore\nresume-restore' ]]
  [[ ! -e $work/omavibetv/restore.jsonl && -e $work/omavibetv/restore.jsonl.lock ]]
done
# A previous version may still hold its job lock through a plugin reload.
(
  export XDG_RUNTIME_DIR="$work/previous"
  mkdir "$XDG_RUNTIME_DIR"
  job="$XDG_RUNTIME_DIR/omavibetv-restore.jsonl"
  exec 8>"$job.lock"
  flock -n 8
  printf '%s\n' '{"event":"job"}' > "$job"
  bash maintenance.sh scan | jq -se '.[0].event == "job" and .[1].active' >/dev/null
  [[ ! -e $XDG_RUNTIME_DIR/omavibetv/restore.jsonl.lock ]]
)

# Fresh shell processes: consent, reconnect, no recall, then an unreadable file.
mv ../live.qml ../shell.qml
# Older quota-only and saved-city-only consent must not enable expanded feeds.
sharing="$XDG_STATE_HOME/omavibetv/sharing.json"
legacy="$XDG_STATE_HOME/omavibetv-sharing-$unit.json"
printf '{"device":"%s","shared":["agents","weather"]}' "$unit" > "$legacy"
printf '{"device":"%s","shared":["weather"],"autoLocation":true}' "$other" > "$XDG_STATE_HOME/omavibetv-sharing-$other.json"
mkdir -p "$XDG_CACHE_HOME/omavibetv"
touch "$XDG_CACHE_HOME/omavibetv"/{weather.json,unrelated}
touch "$work/omavibetv-sync-$other.json"
# Only startup performs the migration. Settings probes leave the files alone.
TV_LIVE_TEST=opt-in bash maintenance.sh vault-status >/dev/null
[[ -f $legacy && ! -e $sharing && -f $XDG_CACHE_HOME/omavibetv/weather.json ]]
phases=(opt-in offline reconnect restore forgotten)
if [[ -n ${TV_VAULT_HELPER:-} ]]; then phases+=(corrupt); fi
phases+=(updates wifi-controls git-update)
for phase in "${phases[@]}"; do
  if [[ $phase == git-update ]]; then
    # A real local Git origin exercises the automatic check and panel handoff.
    export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1 GIT_ALLOW_PROTOCOL=file
    gitdir=$HOME/.config/omarchy/plugins/omavibetv
    mkdir -p "$work/origin/plugin" "$(dirname "$gitdir")"
    cp -a "$work/ui/"{Commons,Ui,services,plugins,shell.qml,live.py} "$work/origin/"
    cp -r ./{*.qml,*.js,*.sh,components,i18n,qmldir,omavibetv-helper} "$work/origin/plugin/"
    git -C "$work/origin" init -q -b main
    git -C "$work/origin" config user.name Fixture
    git -C "$work/origin" config user.email test@example.invalid
    git -C "$work/origin" add .
    git -C "$work/origin" commit -qm initial
    git clone -q "$work/origin" "$gitdir"
    git -C "$work/origin" commit --allow-empty -qm update
    cd "$gitdir/plugin"
  fi
  if [[ $phase == corrupt ]]; then
    printf 'truncated' > "$XDG_STATE_HOME/omavibetv/connection.enc"
    chmod 600 "$XDG_STATE_HOME/omavibetv/connection.enc"
  fi
  : > "$work/calls"
  # Capturing the full navigation sequence adds a render wait per screen.
  TV_LIVE_TEST=$phase timeout 60 quickshell -p "${gitdir:-$work/ui}" --no-color > "$work/live.log" 2>&1 || { tail -30 "$work/live.log"; exit 1; }
  grep 'PASS' "$work/live.log" || { head -30 "$work/live.log"; tail -10 "$work/live.log"; exit 1; }
  if grep -E '(WARN|ERROR).*(/plugin/|shell.qml:)' "$work/live.log"; then exit 1; fi
  if grep -qERa '(ab){32}' "$work/live.log" "$XDG_STATE_HOME"; then exit 1; fi
  [[ ! -e $XDG_CACHE_HOME/omavibetv/weather.json && -f $XDG_CACHE_HOME/omavibetv/unrelated ]]
  [[ ! -e $work/omavibetv-sync-$other.json && -f $work/omavibetv/sync-$other.json ]]
  jq -e --arg d "$other" '.[$d].shared == ["weather"] and .[$d].autoLocation' "$sharing" >/dev/null
  case $phase in
    opt-in)
      [[ ! -e $legacy && ! -e $XDG_STATE_HOME/omavibetv-sharing-$other.json ]]
      jq -e --arg d "$unit" '.[$d].shared == ["system"]' "$sharing" >/dev/null
      # An obsolete copy must never override newer permissions on restart.
      printf '{"device":"%s","shared":["weather"],"autoLocation":true}' "$unit" > "$legacy"
      if [[ -n ${TV_VAULT_HELPER:-} ]]; then test -s "$XDG_STATE_HOME/omavibetv/connection.enc"; fi
      [[ $(grep -vE '^(detect|lan|vault-status|preview)$' "$work/calls") == $'discover\nchallenge\npair\nremember\nremember' ]]
      # Preview, failed autosave, overlapping edits, step, jump, stale jump, keep selected, advance, coalesced edits.
      [[ $(<view-actions) == $'webPreview\nwebPreview\nviewPrefs\nviewPrefs\nviewPrefs\nview\nview\nview\nviewPrefs\nviewPrefs\nviewPrefs' ]] ;;
    offline|reconnect)
      jq -e --arg d "$unit" '.[$d].shared == ["system"]' "$sharing" >/dev/null
      [[ $(grep -vE '^(detect|lan|vault-status|preview)$' "$work/calls") == recall ]]
      if [[ $phase == offline ]]; then
        jq -e '.available == 13' live-state.json >/dev/null
        # Quota-only cards can remain visible on Overview even with a hidden Agents workspace.
        jq '.agentPages=1 | .agentPage=1' live-state.json > filtered.json
        mv filtered.json live-state.json
      else
        # No pairing, replacement credential, disabled provider read or duplicate clear.
        [[ $(grep -vE '^(status|--sync|\{"op":"lock",)' reconnect-actions) == $'{"op":"agents","clear":true}\n{"op":"weather","clear":true}\nsystem\nsystem' ]]
      fi ;;
    restore)
      jq -e --arg d "$unit" 'has($d) | not' "$sharing" >/dev/null
      test ! -e "$XDG_STATE_HOME/omavibetv/connection.enc"
      [[ $(grep -vE '^(detect|lan|vault-status|discover|preview)$' "$work/calls") == $'recall\nforget-token\nforget-token\ninfo\nsync\nchallenge\npair\nremember\nforget-wifi\nforget-token' ]] ;;
    corrupt)
      test ! -e "$XDG_STATE_HOME/omavibetv/connection.enc"
      [[ $(grep -vE '^(detect|discover)$' "$work/calls") == $'vault-status\nrecall\nforget-token' ]] ;;
    updates) [[ -f $work/cancelled-code ]] ;;
    wifi-controls)
      [[ ! -e paused && -e lost-ack && $(grep -cx wifi-on "$work/calls") == 2 ]]
      if grep -ERaq 'Studio & Caf|53747564696f202620436166c3a9' "$work/live.log" "$XDG_STATE_HOME"; then exit 1; fi ;;
    git-update) [[ $(<"$work/plugin-actions") == install ]] ;;
    forgotten)
      jq -e --arg d "$unit" 'has($d) | not' "$sharing" >/dev/null
      # Startup checks for a saved file, then Settings is visited three times.
      calls=$(grep -vE '^(discover|lan|detect)$' "$work/calls")
      [[ $calls == $'vault-status\nvault-status\nvault-status\nvault-status' ]] || { printf '%s\n' "$calls"; exit 1; } ;;
  esac
done
