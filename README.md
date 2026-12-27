# Mainline Linux 7.1.3 for Xiaomi Redmi 8 (`olive` / `Mi439`)

Custom mainline Linux `7.1.3` kernel port for the **Xiaomi Redmi 8 (`olive`, Qualcomm SDM439 + PMI632)**, calibrated against official Stock MIUI `V12.5.3.0.QCNMIXM` (Android 10) hardware parameters and built with automated GitHub Actions CI.

## Hardware Bring-Up Status

| Component | Status | Notes |
| :--- | :--- | :--- |
| **Display & Touch** | Working | 720×1520 Portrait (`panel-xiaomi-olive-nt36525b`, 12nm DSI PHY `dsi_phy_12nm.c`) |
| **GPU (Adreno 505)** | Working | Freedreno / Mesa hardware acceleration (`a5xx`) |
| **CPU & Power** | Working | Full 2.016 GHz OPP, PSCI `s2idle` APSS XO shutdown |
| **Charging & Battery** | Working | Stock MIUI 3.0 A FCC, JEITA (1950/2450 mA), 6-step thermal backoff, ADC fuel gauge |
| **Audio & Smart PA** | Working | `msm8916-wcd` + Awinic `aw87519` Smart PA driver (`sound/soc/codecs/aw87519.c`) |
| **Video Codec (Venus)** | Working | 720p / 1080p hardware H.264 decode & encode |
| **Camera (CAMSS)** | Working | Rear Sony `imx486` + Front `ov8856` + `camss-csiphy-snps-10-0.c` (`libcamera`) |
| **Vibrator** | Working | PMI632 haptic motor with Stock 2.8 V cap (`qcom,max-level-mv = <2800>`) |
| **IR Blaster** | Working | `/dev/lirc0` |
| **USB Gadget** | Working | ConfigFS NCM networking, ACM serial, and MTP |
| **Wi-Fi** | Partial | Works initially; known reconnect bug under investigation |
| **Rear Flashlight** | Open | PMI632 `SCHGM_FLASH` `VREG_OK=0` under investigation |

## Building Locally

```bash
make O=out ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- xiaomi_olive_defconfig
make O=out ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- -j$(nproc) \
  Image.gz qcom/sdm439-xiaomi-olive.dtb modules
```

Prebuilt `Image.gz`, `sdm439-xiaomi-olive.dtb`, and `modules.tar.xz` artifacts are also built automatically on every push via **GitHub Actions** (see the **Actions** tab).

## Booting on Redmi 8 (`olive`)

Stock Xiaomi ABOOT cannot boot a mainline kernel directly. Flash [`lk2nd-msm8952`](https://github.com/msm8916-mainline/lk2nd) to the `boot` partition (`mmcblk0p52`) and place `Image.gz`, `sdm439-xiaomi-olive.dtb`, and your initramfs on an `ext2`/`ext4` boot partition with `/extlinux/extlinux.conf`.

## License

GPL-2.0-only (Linux kernel).
