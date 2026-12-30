include $(TOPDIR)/rules.mk

PKG_NAME:=c2000-modem
PKG_VERSION:=1.3.0
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0

include $(INCLUDE_DIR)/package.mk

define Package/c2000-modem
  SECTION:=utils
  CATEGORY:=Utilities
  TITLE:=NRadio C2000 5G module support (Ultra MT5700M-CN / Pro+ MEIG SRM810)
  DEPENDS:=+kmod-usb-net-cdc-ncm +kmod-usb-net-rndis +kmod-usb-net +kmod-usb-serial-option \
	$(if $(CONFIG_TARGET_mediatek_filogic_DEVICE_mediatek_nradio_c2000_ultra),+uboot-envtools)
endef

define Package/c2000-modem/description
 5G module helper for the NRadio C2000 series (HC-WT9500 Ultra and HC-WT9174 Pro+).
 A single /usr/sbin/c2000-modem dispatcher detects the board model via
 ywrt-board.sh (unsupported boards get "该机型暂未支持") and runs the backend:
   ultra   - MT5700M-CN: wwan NCM/RNDIS interface, AT polling, signal LEDs,
             SIM bank switch and automatic SIM polling
   proplus - MEIG SRM810 (NU313-LGA): AT queries on USB interface 1.2/1.5
             only (never the 1.4 DIAG port), SIM slot GPIO state, slot switch
 Both expose the same rpcd object "c2000-modem" for luci-app-c2000-modem.
 Also ships /etc/fw_env.config for the Ultra boot-medium switch (removed on
 other boards by the uci-defaults script).
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -static -Os -o $(PKG_BUILD_DIR)/c2000-at $(PKG_BUILD_DIR)/c2000-at.c
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -static -Os -o $(PKG_BUILD_DIR)/c2000-sms $(PKG_BUILD_DIR)/c2000-sms.c
endef

define Package/c2000-modem/conffiles
/etc/fw_env.config
/etc/config/c2000-modem
endef

define Package/c2000-modem/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) ./files/usr/sbin/c2000-modem $(1)/usr/sbin/c2000-modem

	$(INSTALL_DIR) $(1)/usr/bin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/c2000-at $(1)/usr/bin/c2000-at
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/c2000-sms $(1)/usr/bin/c2000-sms

	$(INSTALL_DIR) $(1)/usr/libexec/c2000-modem
	$(INSTALL_BIN) ./files/usr/libexec/c2000-modem/ultra $(1)/usr/libexec/c2000-modem/ultra
	$(INSTALL_BIN) ./files/usr/libexec/c2000-modem/proplus $(1)/usr/libexec/c2000-modem/proplus

	$(INSTALL_DIR) $(1)/usr/libexec/rpcd
	$(INSTALL_BIN) ./files/usr/libexec/rpcd/c2000-modem $(1)/usr/libexec/rpcd/c2000-modem

	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) ./files/etc/init.d/c2000-modem $(1)/etc/init.d/c2000-modem

	$(INSTALL_DIR) $(1)/etc/hotplug.d/net
	$(INSTALL_BIN) ./files/etc/hotplug.d/net/25-c2000-modem $(1)/etc/hotplug.d/net/25-c2000-modem

	$(INSTALL_DIR) $(1)/etc/hotplug.d/iface
	$(INSTALL_BIN) ./files/etc/hotplug.d/iface/01-c2000-modem $(1)/etc/hotplug.d/iface/01-c2000-modem

	$(INSTALL_DIR) $(1)/etc/uci-defaults
	$(INSTALL_BIN) ./files/etc/uci-defaults/90_c2000-modem $(1)/etc/uci-defaults/90_c2000-modem

	$(INSTALL_DIR) $(1)/etc/hotplug.d/iface
	$(INSTALL_BIN) ./files/etc/hotplug.d/iface/02-c2000-ipv6 $(1)/etc/hotplug.d/iface/02-c2000-ipv6

	$(INSTALL_DIR) $(1)/etc
	$(INSTALL_CONF) ./files/etc/fw_env.config $(1)/etc/fw_env.config
	$(INSTALL_DIR) $(1)/etc/config
	$(INSTALL_CONF) ./files/etc/config/c2000-modem $(1)/etc/config/c2000-modem

	$(INSTALL_DIR) $(1)/usr/share/nftables.d/chain-pre/forward_lan
	$(INSTALL_DATA) ./files/usr/share/nftables.d/chain-pre/forward_lan/30-c2000-modem.nft $(1)/usr/share/nftables.d/chain-pre/forward_lan/30-c2000-modem.nft
endef

$(eval $(call BuildPackage,c2000-modem))
