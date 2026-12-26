# YWrt

OpenWrt-based firmware for the **NRadio C2000** series of routers, built on
[ImmortalWrt](https://github.com/immortalwrt/immortalwrt) 25.12 (`openwrt-25.12`).

- Base: OpenWrt 25.12, Linux 6.12.116, `apk` package manager
- Source: full OpenWrt tree in this repository, plus presets and a build script

---

## Supported hardware

| Model | SoC | Wi-Fi | Modem | Status |
|---|---|---|---|---|
| **C2000 Ultra** | MediaTek MT7987A | MT7992, Wi-Fi 7 | TD Tech MT5700 | **v1.1.2** |
| **C2000 pro+** | MediaTek MT7981B | AX3000, WiFi6 | MeiG SRM810 | **v1.1.2** |
| **C2000 Max** | MediaTek MT7987A | MT7993, Wi-Fi 7 | TD Tech MT5700 | experimental, build from source |
| C2000 / C2000 pro / C2000 plus | — | — | — | not supported yet |

> The six C2000 variants are **different boards**, not regional SKUs of one design.
> Check the model name on the label before flashing.

---

## Building from source

The repository is a full OpenWrt tree, so the usual rules apply. Feeds and their
pinned commits are declared in `feeds.conf.default` (the feeds themselves are
**not** committed).

```sh
git clone https://github.com/Yujishuo/YWrt-for-NRadio.git
cd YWrt-for-NRadio

./scripts/feeds update -a
./scripts/feeds install -a

./build.sh ultra     # C2000 Ultra
./build.sh max       # C2000 Max
./build.sh proplus   # C2000 pro+
```

`build.sh` does the following:

- copies the matching preset from `defconfig/` (`c2000-ultra.config`,
  `c2000-max.config` or `c2000proplus.config`) to `.config`; without an
  argument the current `.config` is kept
- generates the `apk` signing keys (`private-key.pem` / `public-key.pem`) with
  `openssl` if they are missing
- validates that `scripts/getver.sh` produces a numeric revision — a malformed
  revision makes `base-files` unpackageable and `apk` rejects it
- checks the number of `=y` symbols after `make defconfig` so a truncated or
  polluted `.config` cannot slip through
- switches the kernel config to `defconfig/config-6.12.{ultra,proplus}`
  according to the model (the Max uses the Ultra kernel config)
- runs `make clean` when switching between the pro+ and the Max or Ultra, so
  nothing built for the other model ends up in the image
- **merges `files-ultra/` temporarily** (MT7992 firmware and DAT) for Ultra
  builds and removes it again on exit
- **always rebuilds the root filesystem.** The install stamps, the cached
  `root.squashfs` and the old images are removed before `make`, so changes in
  `files/` always reach the image.

Output lands in `bin/targets/mediatek/filogic/` and the script prints the MD5.

Notes:

- A locally rebuilt image will **not** match the published checksum (the build
  timestamp and similar data are embedded in the image).
- Building needs a Linux host (or WSL2) with the usual OpenWrt prerequisites.

---

## Repository layout

| Path | Contents |
|---|---|
| `build.sh` | build wrapper: model preset, apk keys, rootfs rebuild |
| `defconfig/c2000-ultra.config` | preset `.config` for the C2000 Ultra |
| `defconfig/c2000-max.config` | preset `.config` for the C2000 Max |
| `defconfig/c2000proplus.config` | preset `.config` for the C2000 pro+ |
| `defconfig/config-6.12.*` | per-model kernel configs |
| `defconfig/low-mem-512m/` | additional presets for other SoC / Wi-Fi combinations, experimental |
| `files/` | overlay copied into the root filesystem after packaging |
| `files-ultra/` | Ultra-only MT7992 firmware and DAT, merged into `files/` for Ultra builds |
| `package/mtk-wifi-prebuilt/` | prebuilt closed-source MediaTek Wi-Fi drivers (`.ko`) and firmware |
| `package/`, `target/`, `tools/`, `toolchain/` | OpenWrt tree |
| `version` | revision string consumed by `base-files` when `.git` is absent |

---

## Limitations

- Only the **C2000 Ultra** and **C2000 pro+** are supported, and the **C2000 Max**
  is experimental; their images are not interchangeable. Do not flash any other C2000 model.
- 5G modems are supported only in the per-model pairing: **TD Tech MT5700**
  (Ultra, Max) and **MeiG SRM810** (pro+). Other 4G/5G modems are not adapted yet.
- SMS works only with the external SIM slot; on some SIMs enabling IMS may
  prevent automatic 5G registration.
- Wi-Fi channels are chosen automatically by the driver by default (possibly
  2.4 GHz channel 12/13 or a 5 GHz DFS channel). Pin channel and bandwidth
  manually in crowded environments or where channels are restricted.
- The board has no RTC: the clock starts from a fixed value at power-on and is
  corrected after NTP sync.

---

## Acknowledgements

- Thanks to the [OpenWrt](https://openwrt.org/) team and all its contributors
- Thanks to the [ImmortalWrt](https://github.com/immortalwrt/immortalwrt) team and all its contributors
- Thanks to deepsleepv4 for their help and support
- Thanks to Tai-Wei for their help and support

---

## Licensing and third-party components

- The OpenWrt tree is distributed under the licenses found in `LICENSE` and
  `LICENSES/` (predominantly GPL-2.0).
- The default theme, **vantage**, is licensed under Apache-2.0.
- Prebuilt **closed-source MediaTek Wi-Fi driver and factory firmware/calibration
  blobs** are redistributed here for compatibility with the hardware they ship
  on. They are not covered by the GPL and no source is available for them.

Provided as is, without warranty of any kind. Flashing firmware is done at your
own risk.

---

## 中文说明

> 完整中文版见 [README.zh-CN.md](README.zh-CN.md)。

YWrt 是给**鲲鹏无限 NRadio C2000 系列**做的 OpenWrt 固件，基于 ImmortalWrt 25.12。

- **支持 C2000 Ultra（MT7987A + MT7992，鼎桥 MT5700 模组）、 C2000 Max（MT7987B + MT7993，鼎桥 MT5700 模组）与 C2000 pro+（MT7981B + MT7976，美格 SRM810 模组）**。三个机型的固件互不通用，C2000 系列其它型号**不要跨型号刷**。

完整刷机步骤和已知问题见 [Releases](https://github.com/Yujishuo/YWrt-for-NRadio/releases) 页面里的说明。
