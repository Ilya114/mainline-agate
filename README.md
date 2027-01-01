## Mainline Arch Linux ARM (Claude Opus 5.6-powered, WIP) on Xiaomi 11T (agate)

> [!IMPORTANT]
> **This description is for reference only. It does not represent any commitment to develop mainline Linux on Xiaomi 11T in any way, nor does it mean that all functions will be available or development will be completed forever. You should not buy this device for the purpose of using mainline Linux on it, and hope that it will have complete functions in the end. The functions available today should be considered as the most you can get.We should take this into consideration when purchasing.**

> [!WARNING]
> **This port has been written with Claude Opus 5.6. So, trash code, some bugs, some problems and etc could be present. This repository is only experimental to show, what agate can do.**

> [!WARNING]
> **This port is including very much of AI-patches with different quality, I tested nearly all of components, but could lost some sort of bugs.**

<img width="216" height="479.8" alt="screenshot-2026-12-29-100620" src="https://github.com/user-attachments/assets/9e49f879-13f5-49d3-bc60-6c82c6e86730" />
<img width="216" height="479.8" alt="screenshot-2026-12-29-100610" src="https://github.com/user-attachments/assets/b2c8973a-0f96-448c-895a-5d27cb0062b9" />

### Status of port (probably doesn't list every bug)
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

### Installation

WIP

### Build the custom kernel

WIP

### Credits
- [Twaik Yont](https://github.com/twaik)
- [Xiaomi 11T downstream kernel](github.com/MiCode/Xiaomi_Kernel_OpenSource/tree/agate-u-oss)
- [Xiaomi POCO X3 GT mainline kernel](https://github.com/MT6891-Mainline/linux/tree/7.3.4-mt6893-xiaomi-chopin)
- [OPPO Reno 5 Pro mainline kernel](github.com/mt6889-mainline/linux)
