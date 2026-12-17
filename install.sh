#!/bin/bash
# RedrixSOFAudio installer for the HP Elite Dragonfly Chromebook (Redrix) Hackintosh.
#
# Installs the CoreAudio HAL plugin AND copies the kext into your OpenCore
# EFI/OC/Kexts folder (it mounts EFI partitions to find the one with OpenCore).
# It never edits config.plist — you must ensure RedrixSOFAudio.kext is listed
# under Kernel > Add yourself. If no EFI/OC/Kexts is found, nothing is written
# there and you get a manual-copy hint.
#
# Usage:  sudo ./install.sh
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"

# Locate the bundles — works for the release zip (flat) and the source tree.
KEXT="$HERE/RedrixSOFAudio.kext"
[ -d "$KEXT" ] || KEXT="$HERE/kext/RedrixSOFAudio.kext"
PLUGIN="$HERE/RedrixSOFAudioPlugin.driver"
[ -d "$PLUGIN" ] || PLUGIN="$HERE/plugin/RedrixSOFAudioPlugin.driver"

if [ ! -d "$KEXT" ] || [ ! -d "$PLUGIN" ]; then
    echo "Error: RedrixSOFAudio.kext / RedrixSOFAudioPlugin.driver not found."
    echo "       Build them first:  make -C kext && make -C plugin"
    exit 1
fi

if [ "$(id -u)" -ne 0 ]; then
    echo "Error: run with sudo:  sudo ./install.sh"
    exit 1
fi

echo "=== RedrixSOFAudio installer ==="

# --- HAL plugin (fixed path on macOS) ---
mkdir -p /Library/Audio/Plug-Ins/HAL
rm -rf /Library/Audio/Plug-Ins/HAL/RedrixSOFAudioPlugin.driver
cp -R "$PLUGIN" /Library/Audio/Plug-Ins/HAL/
# The source tree may live on exFAT/the network, where everything looks like
# 0700. coreaudiod runs as _coreaudiod, so the copy must be world-readable or
# it silently fails to load.
chown -R root:wheel /Library/Audio/Plug-Ins/HAL/RedrixSOFAudioPlugin.driver
chmod -R a+rX /Library/Audio/Plug-Ins/HAL/RedrixSOFAudioPlugin.driver
echo "[OK] plugin -> /Library/Audio/Plug-Ins/HAL/"

# --- Kext: find EFI/OC/Kexts on the boot disk's EFI partition(s) ---
OC_KEXTS=""
BOOT_DISK=$(diskutil info / | awk -F': *' '/Part of Whole/{print $2}')
PHYS_DISK=$(diskutil list "$BOOT_DISK" 2>/dev/null | awk '/Physical Store/{print $NF}' | sed 's/s[0-9]*$//')
[ -z "$PHYS_DISK" ] && PHYS_DISK="$BOOT_DISK"

for part in $(diskutil list "$PHYS_DISK" 2>/dev/null | awk '/EFI/{print $NF}'); do
    diskutil mount "$part" >/dev/null 2>&1 || true
done
for vol in /Volumes/*; do
    if [ -d "$vol/EFI/OC/Kexts" ]; then
        OC_KEXTS="$vol/EFI/OC/Kexts"
        break
    fi
done

if [ -n "$OC_KEXTS" ]; then
    rm -rf "$OC_KEXTS/RedrixSOFAudio.kext"
    cp -R "$KEXT" "$OC_KEXTS/"
    echo "[OK] kext   -> $OC_KEXTS/"
else
    echo "[!!] No EFI/OC/Kexts found — copy RedrixSOFAudio.kext to your OC Kexts folder manually."
fi

launchctl kickstart -kp system/com.apple.audio.coreaudiod >/dev/null 2>&1 || true
echo "[OK] coreaudiod restarted"

echo ""
echo "Done. The HAL plugin is active now; reboot for the kext to load."
echo "NOTE: make sure RedrixSOFAudio.kext is listed in config.plist  Kernel > Add."
