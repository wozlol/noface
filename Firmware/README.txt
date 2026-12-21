FoxWizard firmware, the current release

These are the three firmware files that run on a FoxWizard, the same ones woz.lol/fox installs. Every FoxWizard runs the main firmware. The Hella also runs the other two.

foxwizard-firmware-2.38.uf2        Main firmware 2.38, every FoxWizard. Source: FoxWizard_Main, tag v2.38.
foxwizard-host-13.uf2              USB Host side 13, the Hella's right USB port. Source: FoxWizard_USB_Host.
foxwizard-bluetooth-18-full.bin    Bluetooth side 18, the Hella's Bluetooth and left USB port. Source: FoxWizard_Bluetooth, tag bluetooth-18.

The USB Host side file is tested on hardware. Bluetooth side 18 is tested on hardware. Main firmware 2.38 is tested on hardware.

The easy way: open https://woz.lol/fox/ in Chrome, connect the FoxWizard, and click the yellow badge, then Update Now. It updates all three.

By hand: the main firmware steps are in MANUAL.md under Firmware Update. The USB Host side and Bluetooth side steps are in HARDWARE.md under Updating a module by hand.

Noface aka Reface Jr

noface-firmware-2.38-build3-full.bin   Noface build 3, the whole keyboard: FoxWizard 2.38, its Bluetooth side and the sound engine on one ESP32-S3. It shows as Noface over USB and Bluetooth. The sound engine sleeps until a DAC is fitted. Button B can step presets, and the screen shows the preset number. The screen keeps its last message until a note is played, and the stick reads faster and settles back to center. Source: FoxWizard_Noface, branch noface, commit 3eab523. Tested on hardware.

To flash it: hold BOOT on the ESP32-S3 board and plug its USB port into a computer, then let go. In Chrome or Edge open https://espressif.github.io/esptool-js/, click Connect and pick the port, set the flash address to 0x0, choose this file and click Program. Unplug it and plug it in again when it is done. From source, FoxWizard_Noface/build_noface.sh then flash_noface.sh does the same with no buttons.
