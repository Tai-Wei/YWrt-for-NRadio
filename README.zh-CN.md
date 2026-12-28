# YWrt

基于 [ImmortalWrt](https://github.com/immortalwrt/immortalwrt) 25.12（`openwrt-25.12`）构建、
面向**鲲鹏无限 NRadio C2000** 系列路由器的 OpenWrt 固件。

- 底座：OpenWrt 25.12、Linux 6.12.116、`apk` 包管理器
- 源码：本仓库内含完整 OpenWrt 源码树，另附配置预设与构建脚本

---

## 支持的硬件

| 型号 | SoC | 无线 | 模组 | 状态 |
|---|---|---|---|---|
| **C2000 Ultra** | 联发科 MT7987A | MT7992，WiFi 7 | 鼎桥 MT5700 | **v1.1.5** |
| **C2000 pro+** | 联发科 MT7981B | AX3000，WiFi6 | 美格 SRM810 | **v1.1.5** |
| **C2000 Max** | 联发科 MT7987B | MT7993，WiFi 7 | 鼎桥 MT5700 | **v1.1.5**（实验性） |
| C2000 / C2000 pro / C2000 plus | — | — | — | 暂不支持 |

> C2000 的六个型号是**不同的主板**，不是同一款设计的区域版本。
> 刷机前请先核对机身标签上的型号。

---

## 从源码构建

本仓库是一份完整的 OpenWrt 源码树，因此沿用常规做法。feeds 的来源与固定
commit 在 `feeds.conf.default` 中声明（feeds 内容本身**不**随仓库提交）。

```sh
git clone https://github.com/Yujishuo/YWrt-for-NRadio.git
cd YWrt-for-NRadio

./scripts/feeds update -a
./scripts/feeds install -a

./build.sh ultra     # C2000 Ultra
./build.sh max       # C2000 Max
./build.sh proplus   # C2000 pro+
```

`build.sh` 做了以下几件事：

- 按机型把 `defconfig/` 下的预设（`c2000-ultra.config`、
  `c2000-max.config` 或 `c2000proplus.config`）
  拷成 `.config`；不带参数时沿用当前 `.config`
- 若 `private-key.pem` / `public-key.pem` 缺失，用 `openssl` 生成 `apk` 签名密钥
- 校验 `scripts/getver.sh` 输出的版本号是数字形式 —— 版本号格式不对会导致
  `base-files` 无法打包，进而被 `apk` 拒绝
- `make defconfig` 之后校验 `=y` 符号数量，防止被截断或污染的 `.config` 混过检查
- 按机型切换 `defconfig/config-6.12.{ultra,proplus}` 内核配置（Max 与 Ultra 共用）
- 在 pro+ 和 Max / Ultra 之间切换时先执行 `make clean`，避免把上一个机型的编译结果打进固件
- **Ultra 构建时临时合入 `files-ultra/`**（MT7992 固件与 DAT），退出时还原
- **每次都重新生成根文件系统。** 编译前先删掉安装标记、缓存的 `root.squashfs`
  和旧镜像，保证 `files/` 的改动都进入新镜像。

产物落在 `bin/targets/mediatek/filogic/`，脚本会打印 MD5。

注意：

- 本地重新编译出的镜像**不会**与发布包校验值一致（构建时间等会写进镜像）。
- 构建需要 Linux 主机（或 WSL2），并装好 OpenWrt 的常规编译依赖。

---

## 仓库结构

| 路径 | 内容 |
|---|---|
| `build.sh` | 构建外壳脚本：机型预设、apk 密钥、重新生成根文件系统 |
| `defconfig/c2000-ultra.config` | C2000 Ultra 的预设 `.config` |
| `defconfig/c2000-max.config` | C2000 Max 的预设 `.config` |
| `defconfig/c2000proplus.config` | C2000 pro+ 的预设 `.config` |
| `defconfig/config-6.12.*` | 两个机型各自的内核配置 |
| `defconfig/low-mem-512m/` | 面向其它 SoC / 无线组合的预设，实验性质 |
| `files/` | 打包之后覆盖进根文件系统的覆盖层 |
| `files-ultra/` | Ultra 专属的 MT7992 固件与 DAT，构建 Ultra 时临时合入 `files/` |
| `package/mtk-wifi-prebuilt/` | 预编译的联发科闭源无线驱动（`.ko`）与固件 |
| `package/`、`target/`、`tools/`、`toolchain/` | OpenWrt 源码树 |
| `version` | 当 `.git` 目录缺失时供 `base-files` 使用的版本字符串 |

---

## 已知限制

- 仅支持 **C2000 Ultra** 与 **C2000 pro+**，**C2000 Max** 为实验性支持，固件互不通用；不要刷其它 C2000 型号。
- 5G 模组仅适配随机型搭配的 **鼎桥 MT5700**（Ultra、Max）与 **美格 SRM810**（pro+）；
  其它 4G/5G 模组尚未适配。
- 短信功能仅外置卡槽 SIM 可开启；部分 SIM 开启 IMS 后可能无法自动注册 5G 网络。
- 无线信道默认由驱动自动选择（可能落到 2.4 GHz 信道 12/13 或 5 GHz DFS 信道）；
  在干扰严重或信道受限的环境中请自行固定信道与频宽。
- 整机无 RTC，上电时间从固定值起跳，NTP 同步后自动纠正。

---

## 致谢

- 感谢 [OpenWrt](https://openwrt.org/) 开发者团队及所有贡献者
- 感谢 [ImmortalWrt](https://github.com/immortalwrt/immortalwrt) 开发者团队及所有贡献者
- 感谢 deepsleepv4 的帮助与支持
- 感谢 Tai-Wei 的帮助与支持

---

## 授权与第三方组件

- OpenWrt 源码树按其 `LICENSE` 与 `LICENSES/` 中列明的许可证分发
  （以 GPL-2.0 为主）。
- 默认主题 **vantage** 采用 Apache-2.0 许可证。
- 预编译的**联发科闭源无线驱动与出厂固件/校准数据**在此再分发，
  目的仅为与其所搭载的硬件保持兼容。它们**不受 GPL 覆盖**，也没有可用源码。

本固件按原样提供，不附带任何形式的担保。刷机风险自负。

---

## English

An English version of this document is available in [README.md](README.md).
