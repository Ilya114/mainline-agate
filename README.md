# Mainline Arch Linux ARM (Claude Opus 5.6-powered, WIP) on Xiaomi 11T (agate)

> [!IMPORTANT]
> **This description is for reference only. It does not represent any commitment to develop mainline Linux on Xiaomi 11T in any way, nor does it mean that all functions will be available or development will be completed forever. You should not buy this device for the purpose of using mainline Linux on it, and hope that it will have complete functions in the end. The functions available today should be considered as the most you can get. We should take this into consideration when purchasing.**

> [!WARNING]
> **This port has been written with Claude Opus 5.6. So, trash code, some bugs, some problems and etc could be present. This repository is only experimental to show, what agate can do.**

> [!WARNING]
> **This port is including very much of AI-patches with different quality, I tested nearly all of components, but could lost some sort of bugs.**

<img width="216" height="479.8" alt="screenshot-2026-12-29-100620" src="https://github.com/user-attachments/assets/9e49f879-13f5-49d3-bc60-6c82c6e86730" />
<img width="216" height="479.8" alt="screenshot-2026-12-29-100610" src="https://github.com/user-attachments/assets/b2c8973a-0f96-448c-895a-5d27cb0062b9" />

## Status of port (probably doesn't list every bug)
| Feature                | Notes                                           | Status         |
|------------------------|-------------------------------------------------|----------------|
| ⌨️ Side buttons        |                                                 | ✅            |
| 📶 Cellular Data       | Via ModemManager, SIM 2 enables via terminal    | ✅            |
| 💬 SMS                 | Via ModemManager, SIM 2 enables via terminal    | ✅            |
| 📱 Display             | 60/120 Hz switcher works in Phosh               | ✅            |
| 🛜 WiFi                | MediaTek driver, not pure mainline              | ✅            |
| 📦 UFS                 |                                                 | ✅            |
| 🔵 Bluetooth           | MediaTek driver, not pure mainline              | ✅            |
| 🎆 GPU                 | Panfrost & custom PanVK driver (Panfrost spoofed as G57-MC9)   | ✅            |
| 🔋 Battery             | Fuel gauge                                      | ✅            |
| 🪵 USB                 | OTG                                             | ✅            |
| 🔊 Audio               |                                                 | ✅            |
| 👆 Touch               |                                                 | ✅            |
| 📳 Vibration motor     |                                                 | ✅            |
| 🔦 Flashlight          |                                                 | ✅            |
| 💤 Suspend             | s2idle, 15-18% battery drain overnight          | ✅            |
| 🌡️ Thermal zones       | Some workarounds still present                  | ✅            |
| 🧭 Sensors             | Except proximity (virtual ultrasonic sensor), compass requires calibration  | ✅            |
| 📞 Cellular Calls      | Including sound and microphone in calls         | ✅            |
| 🔌 Charge              | LN8000, limited to 18W, offline also works      | ✅            |
| 🛰️ GPS                 | L5 not yet finished, so weak signal             | ✅            |
| 🎙️ Microphones         | All three mic works                             | ✅            |
| 📸 Camera Flash        |                                                 | ✅            |
| 📸 Camera              | All cameras work (except macro), no ISP and hardware decoding  | ✅            |
| 🏷️ NFC                 |                                                 | ❌            |
| 🧬 Fingerprint scanner |                                                 | ❌            |

## Installation

> [!WARNING]
> All your data, including Android's, will be erased! Back up now, and keep copies of `boot_a`, `nvdata`, `nvcfg`, `protect1` and `protect2`: they hold your IMEI and calibration.

The bootloader must be unlocked, and slot A must be active (`fastboot getvar current-slot`).
### Clone this repo:

`git clone https://github.com/Ilya114/mainline-agate -b 7.3.4-mt6893-xiaomi-agate --depth=1`

### Enter the cloned repo and build kernel

`cd mainline-agate && bash builders/build-kernel.sh`

### Build the rootfs

`bash builders/build-arch.sh all --with-panvk`

By default, without `--with-panvk`, the rootfs builts without PanVK, only with Panfrost

### Flash the rootfs and the kernel

`fastboot flash userdata build/userdata-agate.img && fastboot flash boot_a build/boot-agate.img`

### Reboot to the system (first boot will take a while because scripts will copy firmware files to bring up the modem, WiFi/BT etc.

`fastboot reboot`

### That's all!

## Notes

There are some scripts and daemons which are needed for the drivers and the system to work correctly (they are put into `/usr/local/bin`):

- `agate-call`: for sound in calls (microphone, earpiece and speakers)
- `agate-battery` and `agate-i2cget`: to check the current battery and charger status
- `agate-modem`: to start the modem, give it its files and set up the APN and the SIM card
- `agate-wireless`: to start Wi-Fi and Bluetooth
- `agate-wifi-files`: to copy the Wi-Fi firmware, the speaker protection and the GPS program from the Android partitions of the phone (read-only)
- `agate-sleep`: to put the phone to sleep, and back to sleep after a short wake-up by the modem
- `fbkeyboard`: an on-screen keyboard for the text console, when the desktop is not running
- `bootloader`: to reboot into fastboot (immediately, without asking)
- `agate-tool`: the program behind `bootloader` and `agate-i2cget`, which are links to it

Three more scripts are there only for the installation and are removed at the next start after they have done their work:

- `agate-firstboot`: finishes the installation of the packages and gives the file system the whole partition
- `agate-setup`: creates the keys for pacman
- `agate-phone-setup`: sets up the modem and the GPS

`agate-update` is inside the boot image. At every start it brings the files of this project on the phone up to date, so flashing `boot_a` is enough for an update.

Most of them are started automatically. Only `agate-battery`, `bootloader` and the `status` commands (`agate-modem status`, `agate-call status`) are meant to be run by hand.

## Forked/added apps and packages

Patched by this project (the patches are in [`patches/`](patches), their authors are listed in [`patches/README.md`](patches/README.md)):

- [ModemManager](https://gitlab.freedesktop.org/mobile-broadband/ModemManager) (`modemmanager-agate`): support for the MediaTek modem of the phone (calls, SMS, mobile data, choice of the SIM card)
- [libcamera](https://libcamera.org/) (`libcamera-agate`): autofocus and the cameras of the Xiaomi 11T
- [Snapshot](https://apps.gnome.org/Snapshot/) (`snapshot-agate`): flash button and focus by touch
- [OpenGPS](https://github.com/mt6889-mainline/opengps-mt6889): GPS receiver, with the Xiaomi 11T and GeoClue support added
- [Mesa with PanVK](https://github.com/mt6889-mainline/mesa) (`vulkan-panfrost-agate`): experimental Vulkan driver for the Mali-G77, only with `--with-panvk`
- [fbkeyboard](https://github.com/bakonyiferenc/fbkeyboard): on-screen keyboard for the text console

### Credits
- [Twaik Yont](https://github.com/twaik)
- [Others](patches/README.md)
