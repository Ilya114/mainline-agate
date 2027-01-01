# Patches

Each folder belongs to one program. The patches change that program and are under its license.
Every patch names its author in the `From:` line; files taken from elsewhere keep their
copyright and license headers.

| Folder | Program | Base | License |
|---|---|---|---|
| `linux` | [Linux for the Xiaomi POCO X3 GT](https://github.com/MT6891-Mainline/linux) (`linux/` of this repository) | `48783d25aae2` | GPL-2.0-only, single files as their SPDX line says |
| `libcamera` | [libcamera](https://libcamera.org/) | `v0.7.2` | LGPL-2.1-or-later, tuning file CC0-1.0 |
| `snapshot` | [Snapshot](https://gitlab.gnome.org/GNOME/snapshot) | `51.0` | GPL-3.0-or-later |
| `modemmanager` | [ModemManager](https://gitlab.freedesktop.org/mobile-broadband/ModemManager) | `7f0bf17ab518` (1.25.95) | GPL-2.0-or-later, the library LGPL-2.1-or-later |
| `panvk` | [Mesa](https://gitlab.freedesktop.org/mesa/mesa), built only with `--with-panvk` | `6bdce2d3e53f` (27.0.0-devel) | MIT |
| `opengps` | [OpenGPS for the MT6885](https://github.com/mt6889-mainline/opengps-mt6889) | `ed5e95d0a3c1` (0.3.2) | GPL-2.0-or-later |

Patches by "Claude" were written with Claude for this phone. The others, and what those by
"Claude" build on:

## linux

- **miyoubiix**, [mt6889-mainline/linux](https://github.com/mt6889-mainline/linux): modem transport
  (CCCI, DPMAIF), sensor hub, camera receivers and capture (CSI, SENINF, CAMSV), GPS data links,
  clocks and power domains of the MT6885 and MT6893.
- **martinako**, [linux-oneplus-nord-2t](https://github.com/martinako/linux-oneplus-nord-2t), and
  **bluelightsaber**, [oneplusnord2-5g-pmos](https://github.com/bluelightsaber/oneplusnord2-5g-pmos):
  fixes for Wi-Fi.
- **denialwm**, [linux-perpetua](https://github.com/denialwm/linux-perpetua): the CCCI and DPMAIF
  transport of the modem, through mt6889-mainline.
- **Xiaomi**, [kernel of the Xiaomi 11T](https://github.com/MiCode/Xiaomi_Kernel_OpenSource/tree/agate-u-oss),
  GPL-2.0, with drivers of MediaTek, STMicroelectronics, Awinic, Lion Semiconductor, Texas
  Instruments and The Linux Foundation: registers, sequences and limits for the screen, touch,
  vibration, charging, the cameras and calls. The drivers name their source at the top.
- **Linaro**: `s5khm2.c` and `ov16a1q.c` have the structure of `s5kjn1.c`.
- **Julian Winkler** and **Ferenc Bakonyi**, [fbkeyboard](https://github.com/bakonyiferenc/fbkeyboard),
  GPL-3.0-or-later: the keyboard before Phosh, `tools/agate/fbkeyboard.c`, a program of its own.
- **Serlk**, [titan2-tools](https://github.com/Serlk/titan2-tools), GPL-2.0-or-later: the protocols in
  `tools/agate/arch/agate-modem` and `agate-call` (ccci-fsd, ccci-rpcd, t2-speechd).

`0001` to `0017` are the imported ones, unchanged and by their authors. After them comes one patch for each
driver or topic, then the device tree, the configuration and `tools/agate`.

## modemmanager

- `0001` is by **Aelin**, postmarketOS.
- `0100` and `0101`, the plugin mtk-ccci, are by **nikuzo**.
- `0102` to `0132` and `0136` are by **Patrick Quinn**, `0133` to `0135` by **Zepto**.
- All of these come from [Marathon-Shell](https://github.com/patrickjquinn/Marathon-Shell),
  `packaging/packages/modemmanager-mtk-ccci`.
- `0200` to `0207` are for the Xiaomi 11T.

## opengps

- The receiver is by **miyoubiix**. The patch adds the Xiaomi 11T, its MT6893 and NMEA for GeoClue.

## panvk

- `0001` to `0009` are by **miyoubiix**, [mt6889-mainline/mesa](https://github.com/mt6889-mainline/mesa),
  branch `mt6889/g77`: PanVK on the Mali-G77. Some are marked as written with a language model.
- `0010` is for the Xiaomi 11T, whose kernel reports the G77 as a G57.

## Not in here

Firmware of the modem, Wi-Fi, GPS and the amplifiers, and the calibration of the phone, are not
free. The system copies them on the phone from its own partitions.
