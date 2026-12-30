include $(TOPDIR)/rules.mk

PKG_NAME:=luci-app-ywrt-ota
PKG_VERSION:=1.0.0
PKG_RELEASE:=2
PKG_LICENSE:=GPL-3.0-or-later

LUCI_TITLE:=YWrt online firmware update
LUCI_DESCRIPTION:=Check, download, verify and install YWrt firmware updates from the update service
LUCI_DEPENDS:=+luci-base +rpcd +rpcd-mod-ucode +uclient-fetch +ca-bundle +ucode +ucode-mod-fs
LUCI_PKGARCH:=aarch64_cortex-a53

include $(TOPDIR)/feeds/luci/luci.mk

# call BuildPackage - OpenWrt buildroot signature
