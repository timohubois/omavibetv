#!/usr/bin/bash
# The native updater may unload our QML while running. Keep the lock and the
# result in the login runtime, not in the checkout or the panel.
set -euo pipefail
umask 077
exec 2>/dev/null

state() { printf '%s\n' "$1"; }
oid() { git -C "$install" rev-parse --verify HEAD; }
record() {
  local tmp
  tmp=$(mktemp "$file.XXXXXXXX") || return 1
  if ! printf '%s %s %s %s\n' "$instance" "$baseline" "$checked" "$1" > "$tmp" || ! mv -fT -- "$tmp" "$file"; then
    rm -f -- "$tmp"
    return 1
  fi
}

# All worker code is passed to the detached bash before the merge can replace
# this script. The child inherits the plugin-update and maintenance locks.
finish_update() {
  local install=$1 file=$2 instance=$3 baseline=$4 checked after result=failed
  if timeout --kill-after=5s 120s omarchy plugin update omavibetv --yes; then result=current; fi
  after=$(oid) || after=$baseline
  [[ $after == "$baseline" ]] || result=restart
  checked=$(date +%s)
  record "$result"
}

main() {
  local action=${1:-} instance=${2:-} install="$HOME/.config/omarchy/plugins/omavibetv" script
  case $action in
    status|auto|check) [[ $# == 2 ]] || { state failed; return; } ;;
    update) [[ $# == 3 && $3 == --confirm-plugin-update ]] || { state failed; return; } ;;
    *) state failed; return ;;
  esac
  # Match the checkout that the native CLI would change. In particular, do
  # not mistake a local archive or a plugin nested inside a repo for a clone.
  if [[ ! -d $install/.git || -L $install || -L $install/.git ]] ||
     ! install=$(realpath -e -- "$install") ||
     ! script=$(realpath -e -- "${BASH_SOURCE[0]}") || [[ $script != "$install/plugin/updates.sh" ]]; then
    state offlineInstall; return
  fi

  local runtime=${XDG_RUNTIME_DIR:-} file baseline checked previous seen head now remote result
  if [[ ! $instance =~ ^[A-Za-z0-9._-]{1,128}$ || $runtime != /* || ! -d $runtime || ! -O $runtime || -L $runtime ]]; then
    state failed; return
  fi
  runtime=$runtime/omavibetv
  if ! mkdir -p -- "$runtime" || [[ ! -O $runtime || -L $runtime ]]; then state failed; return; fi
  file=$runtime/plugin-update.status
  exec 8>>"$runtime/plugin-update.lock"
  if ! flock -n 8; then
    read -r seen baseline checked previous < "$file" || :
    if [[ ${previous:-} == updating ]]; then state updating; else state checking; fi
    return
  fi

  # Do not let a Git environment from a caller select some other repository,
  # show an auth prompt, or launch a transport helper during an automatic check.
  local -a git_env
  mapfile -t git_env < <(git rev-parse --local-env-vars)
  unset "${git_env[@]}"
  export GIT_TERMINAL_PROMPT=0 GIT_ASKPASS=/usr/bin/false SSH_ASKPASS=/usr/bin/false
  export GIT_SSH_COMMAND='ssh -oBatchMode=yes -oStrictHostKeyChecking=yes -oUpdateHostKeys=no'
  export GIT_ALLOW_PROTOCOL=https:ssh:file GIT_OPTIONAL_LOCKS=0
  export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=credential.helper GIT_CONFIG_VALUE_0=''
  if [[ $(git -C "$install" rev-parse --show-toplevel) != "$install" ]] || ! head=$(oid); then
    state failed; return
  fi
  now=$(date +%s)
  read -r seen baseline checked previous < "$file" || :
  if [[ ! ${checked:-} =~ ^(0|[1-9][0-9]{0,9})$ ||
        ! ${previous:-} =~ ^(idle|current|available|failed|updating|restart)$ ]]; then
    baseline=$head checked=0 previous=idle
    record "$previous" || { state failed; return; }
  elif [[ $seen != "$instance" ]]; then
    # A full shell restart clears the notice, but needn't repeat a recent
    # network check if the checkout didn't change.
    if [[ $baseline != "$head" || $previous == updating || $previous == restart ]]; then
      baseline=$head checked=0 previous=idle
    fi
    record "$previous" || { state failed; return; }
  fi
  # Omarchy can leave older QML in memory after a plugin reload. Comparing
  # to the first revision seen by this shell also catches terminal updates.
  if [[ $head != "$baseline" ]]; then state restart; return; fi
  if [[ $previous == updating ]]; then
    # No worker holds the lock: it was interrupted before recording a result.
    checked=$now previous=failed
    record "$previous" || { state failed; return; }
  fi

  case $action in
    status) state "$previous"; return ;;
    auto) if (( now >= checked && now - checked < 12 * 60 * 60 )); then state "$previous"; return; fi ;;
    update)
      if [[ $previous != available ]]; then state "$previous"; return; fi
      # Use the maintenance launcher's lock and retain the legacy one if it
      # already exists. Do not disturb unreviewed job logs in either layout.
      exec 9>>"$runtime/restore.jsonl.lock"
      if [[ -e $runtime-restore.jsonl.lock || -e $runtime-restore.jsonl ]]; then
        exec 7>>"$runtime-restore.jsonl.lock"
        flock -n 7 || { state failed; return; }
      fi
      if ! flock -n 9 || [[ -e $runtime/restore.jsonl || -e $runtime-restore.jsonl ]] ||
         ! result=$(git -C "$install" status --porcelain --untracked-files=normal --ignored=matching | head -c 1) ||
         [[ -n $result ]]; then
        state failed; return
      fi
      checked=$now
      if record updating && setsid -f /usr/bin/bash -c "$(declare -f oid record finish_update); finish_update \"\$@\"" \
        omavibetv "$install" "$file" "$instance" "$baseline" </dev/null >/dev/null; then
        state updating
      else
        record failed || :
        state failed
      fi
      return ;;
  esac

  result=failed checked=$now
  if remote=$(timeout --kill-after=2s 15s git -C "$install" ls-remote --exit-code origin HEAD | head -c 100) &&
     [[ $remote =~ ^([0-9a-f]{40}|[0-9a-f]{64})$'\t'HEAD$ ]]; then
    remote=${BASH_REMATCH[1]}
    if [[ $remote == "$head" ]] || git -C "$install" merge-base --is-ancestor "$remote" "$head"; then
      result=current
    else
      result=available
    fi
  fi
  record "$result" && state "$result" || state failed
}

main "$@"
