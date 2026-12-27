#!/usr/bin/bash
set -euo pipefail
# Only run in the disposable, networkless container created by run.sh.
[[ -f /run/.containerenv && $HOME == /home/tester && $(id -u) == 1010 && $0 == /test/desk.sh ]]
export OMARCHY_PATH=/usr/share/omarchy OMARCHY_SHELL_IPC_TIMEOUT=8s
export XDG_CONFIG_HOME=$HOME/.config XDG_STATE_HOME=$HOME/.local/state XDG_CACHE_HOME=$HOME/.cache XDG_DATA_HOME=$HOME/.local/share
export QT_QPA_PLATFORM=wayland WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_HEADLESS_OUTPUTS=2 WLR_LIBINPUT_NO_DEVICES=1
mkdir -m 700 -p "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME/omarchy/plugins" "$XDG_STATE_HOME/omarchy/current/theme" "$XDG_DATA_HOME"
if [[ ! ${DBUS_SESSION_BUS_ADDRESS:-} ]]; then exec dbus-run-session -- bash "$0" "$@";fi
cd "$HOME"
cp /usr/share/omarchy/config/omarchy/shell.json "$XDG_CONFIG_HOME/omarchy/"
cp /usr/share/omarchy/themes/tokyo-night/colors.toml "$XDG_STATE_HOME/omarchy/current/theme/"
echo tokyo-night > "$XDG_STATE_HOME/omarchy/current/theme.name"
trap 'if (( $? )); then tail -5 /tmp/way.log; rg "omavibetv|ERROR" /tmp/shell.log | tail -30; fi' EXIT
printf 'output HEADLESS-1 mode 1920x1080 pos 0 0 scale 1\noutput HEADLESS-2 mode 3840x2160 pos 1920 0 scale 2\n' >/tmp/sway.conf
sway --config /tmp/sway.conf >/tmp/way.log 2>&1 &
for i in {1..30}; do for f in "$XDG_RUNTIME_DIR"/wayland-*; do if [[ -S $f ]];then export WAYLAND_DISPLAY=${f##*/}; break 2;fi; done; sleep .1; done
: "${WAYLAND_DISPLAY:?}"
SWAYSOCK=$(find "$XDG_RUNTIME_DIR" -type s -name 'sway-ipc*.sock' -print -quit)
export SWAYSOCK
swaymsg -t get_outputs -r | jq -e 'map(select(.active).scale) | sort == [1,2]'
start_shell() {
  quickshell -n -p "$OMARCHY_PATH/shell" --no-color >>/tmp/shell.log 2>&1 &
  qs=$!
  for i in {1..25}; do
    kill -0 "$qs"
    if omarchy-shell shell ping 2>/dev/null; then return; fi
    sleep .25
  done
  return 1
}
check_widgets() {
  local edge=${1:-top}
  for i in {1..25}; do
    if omarchy-shell shell listShellConfig | jq -e --arg edge "$edge" '.bar.position == $edge' >/dev/null &&
      omarchy-shell shell debugBarGeometry | jq -ce --arg edge "$edge" '
        [.. | objects | select(.id == "omavibetv")]
        | select(length == 2 and all(.[]; .visible and .itemVisible and .width > 0 and .height > 0
            and .itemWidth > 0 and .itemHeight > 0
            and (if $edge == "top" then .x > 0 and .y == 0 else .x == 0 and .y > 0 end)))'; then return; fi
    sleep .25
  done
  return 1
}
start_shell
sleep 1
tar -xzf /test/package.tar.gz
omarchy plugin validate omavibetv
(
  cd omavibetv/plugin
  [[ -x /usr/bin/pkexec && -x /usr/bin/setfacl ]]
  ldd ./omavibetv-helper >/tmp/linked
  if grep 'not found' /tmp/linked; then exit 1; fi
  [[ -z $(find "$HOME/omavibetv" -iname '*.zip' -print -quit) ]]
  ./omavibetv-helper detect | jq -e '.candidates==[] and .pending==[] and .usbRestore and .usbInstall and .recoveryReady==false'
  bash maintenance.sh startup | jq -e '.available and (.saved == false)'
  if bash maintenance.sh rehearse > /tmp/empty; then exit 1; fi
  jq -e '.code=="package_unavailable"' /tmp/empty
  if [[ -f /test/reference.zip ]]; then
    directory=$XDG_STATE_HOME/omavibetv/recovery
    mkdir -m700 "$directory"
    original=$(./omavibetv-helper simulate-restore /test/reference.zip | jq -ser 'last | select(.simulated and .verifiedBytes==4194304) | .recoveryKey')
    [[ $original =~ ^[A-Za-z0-9][A-Za-z0-9._+-]{0,129}$ && $original != *..* ]]
    install -m600 /test/reference.zip "$directory/omavibetv-stock-$original.zip"
    bash maintenance.sh scan | jq -e --arg v "$original" '.recoveryReady and .recoveryKeys==[$v]'
    for op in test-install rehearse; do
      bash maintenance.sh "$op" "$original" | jq -se --arg v "$original" 'last | .simulated and .verifiedBytes==4194304 and .recoveryKey==$v'
    done
  fi
)
if [[ -d /test/omavibetv.git ]]; then
  cp -r /test/omavibetv.git "$HOME/"
  omarchy plugin install "file://$HOME/omavibetv.git" --enable --yes
  checkout=$XDG_CONFIG_HOME/omarchy/plugins/omavibetv
  [[ -x $checkout/plugin/omavibetv-helper ]]
  diff -r omavibetv/plugin "$checkout/plugin"
  cmp "$checkout/manifest.json" omavibetv/manifest.json
  (cd "$checkout/plugin"; bash maintenance.sh scan | jq -se 'last | .usbInstall and .usbRestore and .candidates == []')
  check_widgets
  omarchy-shell omavibetv open
  sleep .8
  omarchy-shell omavibetv close
  omarchy plugin update omavibetv --yes
  omarchy plugin remove omavibetv --yes
  [[ ! -e $checkout ]]
  echo 'PASS: native Git installation, runtime parity, panel, update check and removal'
fi

# Model a file-manager move followed by Setup > Plugins > Enable Plugin.
# Check the actual shell registry, without forcing a rescan or placement.
mv omavibetv ~/.config/omarchy/plugins/
for i in {1..25}; do
  if omarchy-plugin-list --json | jq -e 'any(.[]; .id == "omavibetv" and .enabled == false)' >/dev/null; then break; fi
  sleep .2
done
omarchy-plugin-list --json | jq -e 'any(.[]; .id == "omavibetv" and .enabled == false)'
omarchy-plugin-enable omavibetv
check_widgets
# BarIconButton handles orientation for us. Check the actual slots and
# popup on both vertical edges, then return to the stock horizontal bar.
for position in left right top; do
  omarchy bar position "$position"
  check_widgets "$position"
  omarchy-shell omavibetv open
  sleep .8
  omarchy-shell omavibetv close
  echo "PASS: $position bar widget on 1x and 2x outputs and popup commands"
done
# A new shell must load the installed widget from disk without registration again.
kill -TERM "$qs"
wait "$qs" || true
start_shell
check_widgets
echo 'PASS: both widgets survived a shell restart on 1x and 2x outputs'
omarchy plugin disable omavibetv
omarchy plugin enable omavibetv --section right
check_widgets
omarchy-shell omavibetv open
sleep 0.5
omarchy-shell omavibetv close
omarchy plugin remove omavibetv --yes
sleep 0.5
test ! -e "$XDG_CONFIG_HOME/omarchy/plugins/omavibetv"
omarchy-shell shell debugBarGeometry | jq -e '[.. | objects | select(.id?=="omavibetv")] | length==0'
if [[ -f /test/reference.zip ]]; then
  cmp /test/reference.zip "$XDG_STATE_HOME/omavibetv/recovery"/omavibetv-stock-*.zip
fi
test ! -e "$XDG_STATE_HOME/omavibetv/sharing.json"
test ! -e "$XDG_STATE_HOME/omavibetv/connection.enc"
echo 'PASS: stock shell plugin load, bar placement and popup, disable, re-enable, reopen and removal with no consent in disposable session'

# Exercise a remembered connection with synthetic System consent. Keep the
# shipped QML and maintenance script, substituting only an inert helper.
if [[ ! -f /test/reference.zip ]]; then
  tar -xzf /test/package.tar.gz
  cat >omavibetv/plugin/omavibetv-helper <<'MOCK'
#!/usr/bin/bash
set -eu
reply='{"event":"complete","ip":"192.168.10.1","brightness":50,"device":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"'
case $1 in
  vault-status) echo '{"event":"complete","available":true,"saved":true}' ;;
  recall)
    echo recall >>/tmp/actions
    jq -c '.token = ("0" * 64)' <<<"$reply}" ;;
  lan)
    read -r _
    case $4 in
      --sync) echo profile >>/tmp/actions ;;
      status) echo status >>/tmp/actions ;;
      system)
        echo system >>/tmp/actions
        if [[ -e /tmp/delay ]]; then
          echo "$$" >/tmp/collector
          echo collecting >>/tmp/actions
          exec sleep 12
        fi ;;
      *) echo unexpected >>/tmp/actions; exit 1 ;;
    esac
    echo "$reply}" ;;
  *) exit 1 ;;
esac
MOCK
  echo '{"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa":{"device":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","shared":["system"]}}' >/tmp/consent
  cp /tmp/consent "$XDG_STATE_HOME/omavibetv/sharing.json"
  : >/tmp/actions
  mv omavibetv "$XDG_CONFIG_HOME/omarchy/plugins/"
  omarchy-shell shell rescanPlugins
  wait_action() {
    for i in {1..100}; do
      if grep -qx "$1" /tmp/actions; then return; fi
      sleep .1
    done
    sort /tmp/actions | uniq -c
    return 1
  }
  check_session() {
    check_widgets
    wait_action system
    sleep 1
    [[ $(grep -cx recall /tmp/actions) == 1 && $(grep -cx system /tmp/actions) == 1 ]]
    grep -qx profile /tmp/actions
    if grep -qx unexpected /tmp/actions; then return 1; fi
  }
  check_stopped() {
    sleep .5
    if [[ -d /proc/$(</tmp/collector) ]]; then
      ps -o pid,ppid,stat,comm -p "$(</tmp/collector)"
      return 1
    fi
    omarchy-shell shell debugBarGeometry | jq -e '[.. | objects | select(.id?=="omavibetv")] | length==0'
    cmp /tmp/consent "$XDG_STATE_HOME/omavibetv/sharing.json"
    : >/tmp/actions
    sleep 32 # Past two System ticks and the status heartbeat.
    [[ ! -s /tmp/actions ]] || { sort /tmp/actions | uniq -c; return 1; }
  }
  sleep 1
  touch /tmp/delay
  omarchy plugin enable omavibetv
  check_session
  wait_action collecting
  omarchy plugin disable omavibetv
  check_stopped
  echo 'PASS: one remembered session on two outputs; disable cancelled collection and stopped traffic'
  rm /tmp/delay
  omarchy plugin enable omavibetv
  check_session
  : >/tmp/actions
  touch /tmp/delay
  omarchy-shell shell reloadPlugins
  wait_action collecting
  check_session
  omarchy plugin remove omavibetv --yes
  check_stopped
  echo 'PASS: re-enable and reload restored one session; removal cancelled collection and stopped traffic'
fi
if rg 'ERROR.*omavibetv|WARN.*omavibetv.*(\.qml|\.js)' /tmp/shell.log;then exit 1;fi
