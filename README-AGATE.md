## Mainline Arch Linux (Claude Opus 5.6-powered, WIP) on Xiaomi 11T (agate)

> [!IMPORTANT]
> **This description is for reference only. It does not represent any commitment to develop mainline Linux on Xiaomi 11T in any way, nor does it mean that all functions will be available or development will be completed forever. You should not buy this device for the purpose of using mainline Linux on it, and hope that it will have complete functions in the end. The functions available today should be considered as the most you can get.We should take this into consideration when purchasing.**

> [!WARNING]
> **This port has been written with Claude Opus 5.6. So, trash code, some bugs, some problems and etc could be present. This repository is only experimental to show, what agate can do.**

> [!WARNING]
> **This port is including very much of AI-patches with different quality, I tested nearly all of components, but could lost some sort of bugs.**

### Status of port (probably, this one doesn't show all sort of bugs)
| Feature                | Notes                                           | Status         |
|------------------------|-------------------------------------------------|----------------|
| ⌨️ Side buttons        |                                                 | ✅            |
| 📞 Cellular Calls      |                                                 | ❌            |
| 📶 Cellular Data       |                                                 | ❌            |
| 💬 SMS                 |                                                 | ❌            |
| 📱 Display             | 60/120 Hz switcher works in Phosh, no IOMMU     | ✅            |
| 🛜 WiFi                | MediaTek driver, not pure mainline              | ✅            |
| 📦 UFS                 |                                                 | ✅            |
| 🔵 Bluetooth           | MediaTek driver, not pure mainline              | ✅            |
| 🎆 GPU                 | Only panfrost (not PanVK), spoofed on G57-MC9   | ✅            |
| 🔋 Battery             | Fuel gauge                                      | ✅            |
| 🛰️ GPS                 |                                                 | ❌            |
| 🪵 USB                 | OTG                                             | ✅            |
| 🔊 Audio               |                                                 | ✅            |
| 🎙️ Microphones         | Only internal bottom                            | ⚠️            |
| 🧭 Sensors             |                                                 | ❌            |
| 👆 Touch               |                                                 | ✅            |
| 🔌 Charge              | Slow charging, status may be inaccurate         | ⚠️            |
| 📳 Vibration motor     |                                                 | ✅            |
| 🔦 Flashlight          |                                                 | ✅            |
| 📸 Camera Flash        |                                                 | ❌            |
| 🏷️ NFC                 |                                                 | ❌            |
| 📸 Camera              |                                                 | ❌            |
| 🧬 Fingerprint scanner |                                                 | ❌            |

### Installation

WIP

### Build the custom kernel

WIP

### Credits

- github.com/MiCode/Xiaomi_Kernel_OpenSource/tree/agate-u-oss
- https://github.com/MT6891-Mainline/linux/tree/7.3.4-mt6893-xiaomi-chopin
- github.com/mt6889-mainline/linux 
