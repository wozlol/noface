#!/bin/bash
# Flashes the keyboard over its USB port with no buttons: asks the running firmware to restart into the chip's USB download mode,
# writes the firmware, restarts it. Settings, routes and samples stay: only the bootloader, partition table and app are written.
# A keyboard that is already in download mode (BOOT held at reset) is flashed as it is.
set -e
B="${NOFACE_BUILD_DIR:-$(cd "$(dirname "$0")" && pwd)/build}" # git ignores it
OUT="$B/out"
CORE=$(ls -d ~/Library/Arduino15/packages/esp32/hardware/esp32/*/ | tail -1)
ESPTOOL=$(ls -d ~/Library/Arduino15/packages/esp32/tools/esptool_py/*/ | tail -1)esptool
TOOL="$B/noface_tool"
step() { echo "==> $1"; }

[ -f "$OUT/FoxWizard_Noface.ino.bin" ] || { echo "No build in $OUT, run build_noface.sh first"; exit 1; }
if [ ! -x "$TOOL" ] || [ "$(dirname "$0")/noface_tool.swift" -nt "$TOOL" ]; then
  step "Building the USB MIDI helper (one time, about 20 s)"
  swiftc -O "$(dirname "$0")/noface_tool.swift" -o "$TOOL"
fi

# The keyboard is the only Espressif USB device (vendor 0x303A, 12346) and the only Noface plugged in, so the restart request and the
# serial port cannot reach the wrong device. A keyboard still on a build from before the name: NOFACE_PORT=FoxWizard ./flash_noface.sh
step "Checking that the keyboard is the only Noface plugged in"
USB=$(ioreg -p IOUSB -l -w0)
ESP=$(echo "$USB" | grep -c '"idVendor" = 12346' || true)
FOX=$(echo "$USB" | grep -c '"USB Product Name" = "Noface' || true)
if [ "$ESP" -ne 1 ] || [ "$FOX" -gt 1 ]; then
  echo "Plug in only the keyboard: found $ESP Espressif device(s) and $FOX Noface device(s)"; exit 1
fi
if [ "$FOX" -eq 1 ] && ! echo "$USB" | grep -B60 '"idVendor" = 12346' | grep -q '"USB Product Name" = "Noface'; then
  echo "The Noface plugged in is not the keyboard: unplug it and plug in only the keyboard"; exit 1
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
set +e # the write's own result is checked below
"$ESPTOOL" --chip esp32s3 --port "$P" --baud 921600 --before no_reset --after watchdog_reset write_flash \
  0x0 "$OUT/FoxWizard_Noface.ino.bootloader.bin" \
  0x8000 "$OUT/FoxWizard_Noface.ino.partitions.bin" \
  0xe000 "$CORE/tools/partitions/boot_app0.bin" \
  0x10000 "$OUT/FoxWizard_Noface.ino.bin" 2>&1 | grep -E "Wrote|Hash|rror|ailed"
RC=${PIPESTATUS[0]}
set -e
[ "$RC" -eq 0 ] || { echo "The write did not finish cleanly: unplug the USB cable, plug it in again and run this again"; exit 1; }

step "Waiting for the keyboard to start"
for i in $(seq 1 15); do
  sleep 1
  if ioreg -p IOUSB -l -w0 | grep -q '"USB Product Name" = "Noface"'; then step "Done: the keyboard is back as Noface"; exit 0; fi
done
echo "The keyboard did not come back as Noface within 15 s"
exit 1
