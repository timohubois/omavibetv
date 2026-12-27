#!/usr/bin/bash
# Exercise the launcher using only a temporary Git repository, home and runtime.
set -euo pipefail
umask 077
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
trap 'echo "Plugin update test failed at line $LINENO" >&2' ERR
cd "$(dirname "$0")/../.."
export HOME="$work/home" XDG_CONFIG_HOME="$work/config" XDG_RUNTIME_DIR="$work/run"
export GIT_CONFIG_NOSYSTEM=1 GIT_CONFIG_GLOBAL=/dev/null
unset WAYLAND_DISPLAY DISPLAY DBUS_SESSION_BUS_ADDRESS HYPRLAND_INSTANCE_SIGNATURE
install="$HOME/.config/omarchy/plugins/omavibetv"
export TEST_INSTALL=$install
export TEST_NATIVE=/usr/share/omarchy/bin/omarchy-plugin-update
export TEST_GIT=$(command -v git)
mkdir -p "$work/bin" "$work/origin/plugin" "$XDG_RUNTIME_DIR" "$(dirname "$install")"
cp plugin/updates.sh "$work/origin/plugin/"
export PATH="$work/bin:$PATH"
cat > "$work/bin/git" <<'SH'
#!/usr/bin/bash
if [[ $* == *' ls-remote '* ]]; then
  echo check >> "$XDG_RUNTIME_DIR/checks"
fi
export GIT_ALLOW_PROTOCOL=file
exec "$TEST_GIT" "$@"
SH
cat > "$work/bin/omarchy" <<'SH'
#!/usr/bin/bash
set -eu
[[ $# == 4 && $* == 'plugin update omavibetv --yes' ]]
printf '%s\n' "$*" >> "$XDG_RUNTIME_DIR/cli"
echo 'PRIVATE output must not reach the shell or its runtime records'
echo 'PRIVATE failure details must also remain hidden' >&2
# Simulate the shell reloading while the native command is still running.
for ((i = 0; i < 100; ++i)); do
  [[ ! -e $XDG_RUNTIME_DIR/go ]] || break
  sleep 0.05
done
[[ -e $XDG_RUNTIME_DIR/go && ! -e $XDG_RUNTIME_DIR/fail ]]
if [[ -r $TEST_NATIVE ]]; then exec bash "$TEST_NATIVE" omavibetv --yes; fi
git -C "$TEST_INSTALL" fetch --quiet origin HEAD
git -C "$TEST_INSTALL" merge --quiet --ff-only FETCH_HEAD
omarchy-plugin-validate "$TEST_INSTALL"
omarchy-shell shell reloadPlugins
SH
cat > "$work/bin/omarchy-plugin-validate" <<'SH'
#!/usr/bin/bash
[[ $1 == "$TEST_INSTALL" ]]
SH
cat > "$work/bin/omarchy-shell" <<'SH'
#!/usr/bin/bash
[[ $* == 'shell reloadPlugins' ]] || exit 1
echo reload >> "$XDG_RUNTIME_DIR/reloads"
SH
chmod +x "$work/bin/"*

git -C "$work/origin" -c init.defaultBranch=main init -q
git -C "$work/origin" config user.name Fixture
git -C "$work/origin" config user.email fixture@example.invalid
git -C "$work/origin" add plugin/updates.sh
git -C "$work/origin" commit -qm initial
git clone -q -- "$work/origin" "$install"
cp -r "$install/plugin" "$work/unmanaged"

run() { bash "$install/plugin/updates.sh" "$@"; }
expect() {
  local expected=$1 actual
  shift
  actual=$(run "$@" 2>> "$work/stderr")
  if [[ $actual != "$expected" ]]; then
    printf 'Expected %s from %s; got %s\n' "$expected" "$*" "$actual" >&2
    return 1
  fi
}
wait_file() {
  for ((i = 0; i < 80; ++i)); do
    [[ ! -e $1 ]] || return 0
    sleep 0.05
  done
  return 1
}
wait_state() {
  local actual
  for ((i = 0; i < 80; ++i)); do
    actual=$(run status shell-1)
    [[ $actual != "$1" ]] || return 0
    sleep 0.05
  done
  printf 'Expected worker to reach %s; got %s\n' "$1" "$actual" >&2
  return 1
}
commit_origin() {
  # Updating the launcher itself must not invalidate the detached worker.
  echo "# Fixture update: $1" >> "$work/origin/plugin/updates.sh"
  git -C "$work/origin" commit -qam "$1"
}

# An offline folder, even inside some unrelated Git checkout, never probes a remote.
[[ $(bash "$work/unmanaged/updates.sh" auto shell-1) == offlineInstall ]]
[[ $(bash "$work/origin/plugin/updates.sh" update shell-1 --confirm-plugin-update) == offlineInstall ]]
expect failed update shell-1
expect idle status shell-1
[[ ! -e $XDG_RUNTIME_DIR/checks && ! -e $XDG_RUNTIME_DIR/cli ]]
expect current auto shell-1
expect current auto shell-2
[[ $(wc -l < "$XDG_RUNTIME_DIR/checks") == 1 ]]
commit_origin second
expect current auto shell-1
local_head=$(git -C "$install" rev-parse HEAD)
expect available check shell-1
[[ $(git -C "$install" rev-parse HEAD) == "$local_head" && ! -e $install/.git/FETCH_HEAD ]]
[[ $(wc -l < "$XDG_RUNTIME_DIR/checks") == 2 && ! -e $XDG_RUNTIME_DIR/cli ]]

runtime=$XDG_RUNTIME_DIR/omavibetv
# Do not change files while maintenance owns the current or legacy job lock.
for lock in "$runtime/restore.jsonl.lock" "$runtime-restore.jsonl.lock"; do
  (
    exec 7>"$lock"
    flock -n 7
    expect failed update shell-1 --confirm-plugin-update
  )
  rm "$lock"
done
touch "$runtime/restore.jsonl"
expect failed update shell-1 --confirm-plugin-update
rm "$runtime/restore.jsonl"
printf '# local edit\n' >> "$install/plugin/updates.sh"
expect failed update shell-1 --confirm-plugin-update
git -C "$install" checkout -- plugin/updates.sh
[[ ! -e $XDG_RUNTIME_DIR/cli ]]

# A second controller after reload can see but cannot start another worker.
expect updating update shell-1 --confirm-plugin-update
wait_file "$XDG_RUNTIME_DIR/cli"
expect updating status shell-1
expect updating auto shell-1
expect updating update shell-1 --confirm-plugin-update
if flock -n "$runtime/restore.jsonl.lock" true; then
  echo 'Updater released the maintenance lock before the worker finished' >&2
  exit 1
fi
[[ $(wc -l < "$XDG_RUNTIME_DIR/cli") == 1 ]]
touch "$XDG_RUNTIME_DIR/go"
wait_state restart
expect restart auto shell-1
expect current auto new-shell
cmp "$install/plugin/updates.sh" "$work/origin/plugin/updates.sh"
[[ $(wc -l < "$XDG_RUNTIME_DIR/reloads") == 1 ]]
flock -n "$runtime/restore.jsonl.lock" true

# A normal terminal update is also detected on the next local refresh.
commit_origin third
expect available check new-shell
git -C "$install" pull -q --ff-only
expect restart status new-shell
expect current auto shell-1

# A CLI failure is reported after reload without capturing its private output.
commit_origin fourth
expect available check shell-1
touch "$XDG_RUNTIME_DIR/fail"
expect updating update shell-1 --confirm-plugin-update
wait_state failed
[[ $(wc -l < "$XDG_RUNTIME_DIR/cli") == 2 && $(wc -l < "$XDG_RUNTIME_DIR/reloads") == 1 ]]
if grep -rqs PRIVATE "$XDG_RUNTIME_DIR"; then
  echo 'Unexpected native CLI output in the runtime directory' >&2
  exit 1
fi
[[ ! -s $work/stderr ]]

# Missing or unreachable origins fail closed, and failed automatic checks
# aren't replayed every time the plugin reloads.
git -C "$install" remote set-url origin "$work/absent"
expect failed check shell-1
checks=$(wc -l < "$XDG_RUNTIME_DIR/checks")
expect failed auto shell-1
[[ $(wc -l < "$XDG_RUNTIME_DIR/checks") == "$checks" ]]
printf 'Plugin update launcher checks passed\n'
