#!/bin/bash
# Flashes the keyboard over its USB port with no buttons: asks the running firmware to restart into the chip's USB download mode,
# writes the firmware, restarts it. Settings, routes and samples stay: only the bootloader, partition table and app are written.
# A keyboard that is already in download mode (BOOT held at reset) is flashed as it is.
set -e
B="${REFACE_BUILD_DIR:-$HOME/Projects/reface_jr/build}"
OUT="$B/out"
CORE=$(ls -d ~/Library/Arduino15/packages/esp32/hardware/esp32/*/ | tail -1)
ESPTOOL=$(ls -d ~/Library/Arduino15/packages/esp32/tools/esptool_py/*/ | tail -1)esptool
TOOL="$B/reface_tool"
step() { echo "==> $1"; }

[ -f "$OUT/FoxWizard_Reface.ino.bin" ] || { echo "No build in $OUT, run build_reface.sh first"; exit 1; }
if [ ! -x "$TOOL" ] || [ "$(dirname "$0")/reface_tool.swift" -nt "$TOOL" ]; then
  step "Building the USB MIDI helper (one time, about 20 s)"
  swiftc -O "$(dirname "$0")/reface_tool.swift" -o "$TOOL"
fi

port() { ls /dev/cu.usbmodem* 2>/dev/null | head -1; }
P=$(port)
if [ -z "$P" ]; then
  step "Asking the keyboard to restart into download mode"
  "$TOOL" download
  for i in $(seq 1 20); do sleep 1; P=$(port); [ -n "$P" ] && break; echo "    waiting for it, ${i}s"; done
  [ -n "$P" ] || { echo "The keyboard did not come back in download mode"; exit 1; }
fi

step "Flashing on $P (about 30 s)"
"$ESPTOOL" --chip esp32s3 --port "$P" --baud 921600 --before no_reset --after watchdog_reset write_flash \
  0x0 "$OUT/FoxWizard_Reface.ino.bootloader.bin" \
  0x8000 "$OUT/FoxWizard_Reface.ino.partitions.bin" \
  0xe000 "$CORE/tools/partitions/boot_app0.bin" \
  0x10000 "$OUT/FoxWizard_Reface.ino.bin" 2>&1 | grep -E "Wrote|Hash|rror|ailed" || true

step "Waiting for the keyboard to start"
for i in $(seq 1 15); do
  sleep 1
  if ioreg -p IOUSB -l -w0 | grep -q '"USB Product Name" = "FoxWizard"'; then step "Done: the keyboard is back as FoxWizard"; exit 0; fi
done
echo "The keyboard did not come back as FoxWizard within 15 s"
exit 1
