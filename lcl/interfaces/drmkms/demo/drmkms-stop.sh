#!/usr/bin/env bash
# Stop the DRM/KMS demo started by drmkms-run.sh and bring the desktop back.
# Safe to run from SSH or a text VT (Ctrl+Alt+F3) while the screen is black.
set -u

DM=""
for candidate in gdm3 lightdm sddm; do
  systemctl is-enabled --quiet "$candidate" 2>/dev/null && DM="$candidate"
done
[ -n "$DM" ] || DM=gdm3

echo "[drmkms-stop] killing drmkms_gui_demo..."
# SIGINT first: FPC's runtime turns it into a normal shutdown, so stdout
# buffers reach the log; SIGTERM/KILL would lose them.
sudo pkill -INT -f drmkms_gui_demo 2>/dev/null
sleep 2
sudo pkill -f drmkms_gui_demo 2>/dev/null
sudo systemctl stop drmkms-demo-run 2>/dev/null

# drmkms-run.sh's wrapper restarts the display manager when the app exits;
# give it a moment, then force it as a fallback.
sleep 3
if ! systemctl is-active --quiet "$DM"; then
  echo "[drmkms-stop] display manager still down; starting $DM..."
  sudo systemctl start "$DM"
fi
echo "[drmkms-stop] done (desktop: $(systemctl is-active "$DM"))"
