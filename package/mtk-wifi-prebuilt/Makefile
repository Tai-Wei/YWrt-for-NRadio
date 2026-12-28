PKGDIR:=$(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))

include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=mtk-wifi-prebuilt
PKG_VERSION:=2025.06.13~415824
PKG_RELEASE:=1
PKG_LICENSE:=Proprietary

PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)

include $(INCLUDE_DIR)/package.mk

KO:=$(PKGDIR)/ko

ifeq ($(CONFIG_TARGET_mediatek_filogic_DEVICE_hcmt_wt9174),y)
  KO_DIR:=$(KO)/proplus
  PROPLUS:=1
  WARP_VER:=2025.04.08~5f71ec
else
  KO_DIR:=$(KO)/ultra
  PROPLUS:=0
  WARP_VER:=2025.06.13~433271
endif

WIFI7_DIR:=$(KO)/$(if $(CONFIG_MTK_WIFI7_CHIP_MT7993),max,ultra)

define Build/Compile
	true
endef

define KernelPackage/mt_wifi7
  CATEGORY:=MTK Properties
  SUBMENU:=Drivers
  TITLE:=MTK wifi7 AP driver (prebuilt)
  DEPENDS:=+wifi-profile +kmod-mt_wifi_osal +blkid +kmod-cfg80211 +nand-utils \
	+@DRIVER_11BE_SUPPORT +@DRIVER_11AX_SUPPORT +@DRIVER_11AC_SUPPORT \
	+kmod-mediatek_hnat
  FILES:=$(WIFI7_DIR)/mt_wifi.ko
endef

define KernelPackage/mt_wifi7/config
	source "$(PKGDIR)/config-mt_wifi7.in"
endef

define KernelPackage/mt_wifi7/install
	$(CP) -a $(PKGDIR)/extra/kmod-mt_wifi7/. $(1)/
ifeq ($(CONFIG_MTK_WIFI7_CHIP_MT7992),y)
	$(CP) -a $(PKGDIR)/extra-ultra/kmod-mt_wifi7/. $(1)/
endif
	$(INSTALL_DIR) $(1)/$(MODULES_SUBDIR)
	$(INSTALL_BIN) $(WIFI7_DIR)/mt_wifi.ko $(1)/$(MODULES_SUBDIR)/
endef

define KernelPackage/mt_hwifi
  CATEGORY:=MTK Properties
  SUBMENU:=Drivers
  TITLE:=MediaTek HW abstraction layer driver (prebuilt)
  DEPENDS:=+kmod-mt_wifi7 +kmod-mt_wifi_osal
  FILES:=$(KO)/ultra/mtk_hwifi.ko
endef

define KernelPackage/mt_hwifi/config
	source "$(PKGDIR)/config-mt_hwifi.in"
endef

define KernelPackage/mt_hwifi/install
	$(CP) -a $(PKGDIR)/extra/kmod-mt_hwifi/. $(1)/
ifeq ($(CONFIG_MTK_HWIFI_MT7992),y)
	$(CP) -a $(PKGDIR)/extra-ultra/kmod-mt_hwifi/. $(1)/
endif
	$(INSTALL_DIR) $(1)/$(MODULES_SUBDIR)
	$(INSTALL_BIN) $(KO)/ultra/mtk_hwifi.ko $(1)/$(MODULES_SUBDIR)/
endef

define KernelPackage/mt7992
  CATEGORY:=MTK Properties
  SUBMENU:=Drivers
  TITLE:=MediaTek HWIFI MT7992 driver (prebuilt)
  DEPENDS:=kmod-mt_hwifi
  FILES:=$(KO)/ultra/mt7992.ko
endef

define KernelPackage/mt7992/install
	$(CP) -a $(PKGDIR)/extra/kmod-mt7992/. $(1)/
	$(INSTALL_DIR) $(1)/$(MODULES_SUBDIR)
	$(INSTALL_BIN) $(KO)/ultra/mt7992.ko $(1)/$(MODULES_SUBDIR)/
endef

define KernelPackage/mt7993
  CATEGORY:=MTK Properties
  SUBMENU:=Drivers
  TITLE:=MediaTek HWIFI MT7993 driver (prebuilt)
  DEPENDS:=kmod-mt_hwifi
  FILES:=$(KO)/max/mt7993.ko
endef

define KernelPackage/mt7993/install
	$(CP) -a $(PKGDIR)/extra/kmod-mt7993/. $(1)/
	$(INSTALL_DIR) $(1)/$(MODULES_SUBDIR)
	$(INSTALL_BIN) $(KO)/max/mt7993.ko $(1)/$(MODULES_SUBDIR)/
endef

define KernelPackage/mtk_pci
  CATEGORY:=MTK Properties
  SUBMENU:=Drivers
  TITLE:=MediaTek HWIFI PCI driver (prebuilt)
  DEPENDS:=kmod-mt_hwifi +kmod-mt_wifi_osal
  FILES:=$(KO)/ultra/mtk_pci.ko
endef

define KernelPackage/mtk_pci/install
	$(CP) -a $(PKGDIR)/extra/kmod-mtk_pci/. $(1)/
	$(INSTALL_DIR) $(1)/$(MODULES_SUBDIR)
	$(INSTALL_BIN) $(KO)/ultra/mtk_pci.ko $(1)/$(MODULES_SUBDIR)/
endef

define KernelPackage/mtk_wed
  CATEGORY:=MTK Properties
  SUBMENU:=Drivers
  TITLE:=MediaTek HWIFI WED driver (prebuilt)
  DEPENDS:=kmod-mt_hwifi kmod-warp kmod-mtk_pci
  FILES:=$(KO)/ultra/mtk_wed.ko
endef

define KernelPackage/mtk_wed/install
	$(CP) -a $(PKGDIR)/extra/kmod-mtk_wed/. $(1)/
	$(INSTALL_DIR) $(1)/$(MODULES_SUBDIR)
	$(INSTALL_BIN) $(KO)/ultra/mtk_wed.ko $(1)/$(MODULES_SUBDIR)/
endef

define KernelPackage/connac_if
  CATEGORY:=MTK Properties
  SUBMENU:=Drivers
  TITLE:=MediaTek HWIFI CONNAC3/5 interface layer driver (prebuilt)
  DEPENDS:=kmod-mt_hwifi
  FILES:=$(KO)/ultra/connac_if.ko
endef

define KernelPackage/connac_if/install
	$(CP) -a $(PKGDIR)/extra/kmod-connac_if/. $(1)/
	$(INSTALL_DIR) $(1)/$(MODULES_SUBDIR)
	$(INSTALL_BIN) $(KO)/ultra/connac_if.ko $(1)/$(MODULES_SUBDIR)/
endef

define KernelPackage/warp
  CATEGORY:=MTK Properties
  SUBMENU:=Drivers
  TITLE:=MTK warp driver (prebuilt)
  DEPENDS:=@TARGET_mediatek +kmod-mediatek_hnat
  FILES:=$(KO_DIR)/mtk_warp.ko
  VERSION:=$(LINUX_VERSION).$(WARP_VER)-r$(PKG_RELEASE)
endef

define KernelPackage/warp/config
	source "$(PKGDIR)/config-warp.in"
endef

define KernelPackage/warp/install
	$(CP) -a $(PKGDIR)/extra/kmod-warp/. $(1)/
ifeq ($(PROPLUS),1)
	$(INSTALL_DIR) $(1)/lib/firmware
	$(INSTALL_BIN) $(PKGDIR)/extra/warp-proplus/7981_WOCPU0_RAM_CODE_release.bin $(1)/lib/firmware/
endif
	$(INSTALL_DIR) $(1)/$(MODULES_SUBDIR)
	$(INSTALL_BIN) $(KO_DIR)/mtk_warp.ko $(1)/$(MODULES_SUBDIR)/
endef

define KernelPackage/mt_wifi_osal
  CATEGORY:=MTK Properties
  SUBMENU:=Drivers
  TITLE:=MediaTek WiFi OS Abstraction Layer (prebuilt)
  DEPENDS:=+kmod-cfg80211
  FILES:=$(KO)/ultra/mt_wifi_osal.ko
  VERSION:=$(LINUX_VERSION)-r$(PKG_RELEASE)
endef

define KernelPackage/mt_wifi_osal/install
	$(CP) -a $(PKGDIR)/extra/kmod-mt_wifi_osal/. $(1)/
	$(INSTALL_DIR) $(1)/$(MODULES_SUBDIR)
	$(INSTALL_BIN) $(KO)/ultra/mt_wifi_osal.ko $(1)/$(MODULES_SUBDIR)/
endef

define KernelPackage/conninfra
  CATEGORY:=MTK Properties
  SUBMENU:=Drivers
  TITLE:=Conninfra driver (prebuilt)
  FILES:=$(KO)/proplus/conninfra.ko
endef

define KernelPackage/conninfra/config
	source "$(PKGDIR)/config-conninfra.in"
endef

define KernelPackage/conninfra/install
	$(CP) -a $(PKGDIR)/extra/kmod-conninfra/. $(1)/
	$(INSTALL_DIR) $(1)/$(MODULES_SUBDIR)
	$(INSTALL_BIN) $(KO)/proplus/conninfra.ko $(1)/$(MODULES_SUBDIR)/
endef

define KernelPackage/mt_wifi
  CATEGORY:=MTK Properties
  SUBMENU:=Drivers
  TITLE:=MTK wifi AP driver (prebuilt)
  DEPENDS:=+kmod-cfg80211 +kmod-conninfra +kmod-mediatek_hnat +kmod-warp \
	+@DRIVER_11AX_SUPPORT +@DRIVER_11AC_SUPPORT
  FILES:=$(KO)/proplus/mt_wifi.ko $(KO)/proplus/mtk_warp_proxy.ko
endef

define KernelPackage/mt_wifi/config
	source "$(PKGDIR)/config-mt_wifi.in"
endef

define KernelPackage/mt_wifi/install
	$(CP) -a $(PKGDIR)/extra/kmod-mt_wifi/. $(1)/
	$(INSTALL_DIR) $(1)/$(MODULES_SUBDIR)
	$(INSTALL_BIN) $(KO)/proplus/mt_wifi.ko $(1)/$(MODULES_SUBDIR)/
	$(INSTALL_BIN) $(KO)/proplus/mtk_warp_proxy.ko $(1)/$(MODULES_SUBDIR)/
endef

$(eval $(call KernelPackage,mt_wifi7))
$(eval $(call KernelPackage,mt_hwifi))
$(eval $(call KernelPackage,mt7992))
$(eval $(call KernelPackage,mt7993))
$(eval $(call KernelPackage,mtk_pci))
$(eval $(call KernelPackage,mtk_wed))
$(eval $(call KernelPackage,connac_if))
$(eval $(call KernelPackage,warp))
$(eval $(call KernelPackage,mt_wifi_osal))
$(eval $(call KernelPackage,conninfra))
$(eval $(call KernelPackage,mt_wifi))
