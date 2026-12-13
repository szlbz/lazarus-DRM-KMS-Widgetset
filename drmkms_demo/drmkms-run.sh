#!/usr/bin/env bash
# Run a DRM/KMS LCL application, taking the display over from the desktop.
#
# Two launch paths, picked automatically:
#
# 1. From a desktop terminal (DISPLAY set): the whole "stop display manager ->
#    run app -> restore desktop" sequence is detached into a systemd transient
#    unit, so it survives the session that stopping the display manager kills.
#    The screen goes black, then the app appears.  Quit with the app's menu
#    (文件 -> 退出) or from a text VT:  ./drmkms-stop.sh
#
# 2. From SSH or a text VT (no DISPLAY): foreground, as before.  Ctrl+C exits
#    and the desktop is restored.
#
# Usage: ./drmkms-run.sh [app-binary]
#   With no argument, picks drmkms_gui_demo-<uname -m>-linux next to this
#   script, falling back to drmkms_gui_demo.  DRDEMO_PAGE=0..3 selects the
#   start page and is passed through to the app in both paths.

set -u

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ARCH="$(uname -m)"
LOG="$SCRIPT_DIR/drmkms_demo.log"

if [ $# -ge 1 ]; then
  APP="$1"
else
  APP="$SCRIPT_DIR/drmkms_gui_demo-${ARCH}-linux"
  # Deployed copies usually drop the arch suffix.
  [ -x "$APP" ] || APP="$SCRIPT_DIR/drmkms_gui_demo"
fi

if [ ! -x "$APP" ]; then
  echo "drmkms-run: not executable: $APP" >&2
  exit 1
fi

# Only these three display managers are handled; adapt if yours differs.
DM=""
for candidate in gdm3 lightdm sddm; do
  if systemctl is-active --quiet "$candidate" 2>/dev/null; then
    DM="$candidate"
    break
  fi
done

# Page override, forwarded through both sudo (foreground) and systemd (unit).
PAGE_ENV=""
[ -n "${DRDEMO_PAGE:-}" ] && PAGE_ENV="DRDEMO_PAGE=$DRDEMO_PAGE"

if [ -n "${DISPLAY:-}" ]; then
  # ---- Detached path: launched from inside the graphical session. ----
  echo "[drmkms-run] detaching into a systemd unit; the screen will go black,"
  echo "[drmkms-run] then the application takes over.  This terminal may close."
  echo "[drmkms-run] log: $LOG"
  echo "[drmkms-run] quit: app menu 文件->退出, or from a text VT: $SCRIPT_DIR/drmkms-stop.sh"

  # Clear leftovers from a previous run so the unit name is free.
  sudo systemctl stop drmkms-demo-run 2>/dev/null
  sudo pkill -f drmkms_gui_demo 2>/dev/null
  sleep 1

  # The unit does stop-DM -> run-app -> restore-DM.  It runs as root and is
  # independent of the user session, so killing the session (which happens
  # when the display manager stops) does not abort the sequence.
  # LANG must be forwarded: without a locale, fontconfig no longer prefers
  # a CJK face for the zh patterns, the widgetset falls back to a Latin-only
  # font and all Chinese text renders as boxes.
  sudo systemd-run --collect --unit=drmkms-demo-run \
    --description="DRM/KMS fullscreen demo" \
    --setenv="LANG=${LANG:-zh_CN.UTF-8}" \
    ${LC_ALL:+--setenv="LC_ALL=$LC_ALL"} \
    bash -c "systemctl stop ${DM:-gdm3} 2>/dev/null; sleep 1; \
             env ${PAGE_ENV} '$APP' > '$LOG' 2>&1; rc=\$?; \
             chmod 666 '$LOG' 2>/dev/null; \
             systemctl start ${DM:-gdm3} 2>/dev/null; exit \$rc"
  exit $?
fi

# ---- Foreground path: SSH session or text VT. ----
restore_desktop() {
  trap - EXIT INT TERM
  if [ -n "$DM" ]; then
    echo "[drmkms-run] restoring desktop ($DM)..."
    sudo systemctl start "$DM" >/dev/null 2>&1 || \
      echo "[drmkms-run] WARNING: failed to restore $DM; start it manually" >&2
  fi
}
trap restore_desktop EXIT INT TERM

if [ -n "$DM" ]; then
  echo "[drmkms-run] stopping $DM to release DRM master..."
  if ! sudo systemctl stop "$DM"; then
    echo "[drmkms-run] cannot stop $DM" >&2
    exit 1
  fi
  sleep 2
else
  echo "[drmkms-run] no display manager running; assuming DRM master is free"
fi

echo "[drmkms-run] starting $APP (Ctrl+C to exit)"
# sudo drops the environment; pass the start-page override through explicitly.
if [ -n "${DRDEMO_PAGE:-}" ]; then
  sudo DRDEMO_PAGE="$DRDEMO_PAGE" "$APP"
else
  sudo "$APP"
fi
