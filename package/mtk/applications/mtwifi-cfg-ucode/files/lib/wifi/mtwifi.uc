#!/usr/bin/ucode

/*
 * Copyright (C) 2025  chasey-dev <ellenyoung0912@gmail.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */

'use strict';

import * as uci from 'uci';
import * as l1parser from 'l1parser';
import * as fs from 'fs';

import * as driver from 'mtwifi.driver';
import { read_pipe } from 'mtwifi.utils';

// check if driver is installed in kmods
if (!driver.is_kmod()) {
    exit(1);
}

let cursor = uci.cursor();
// load uci config
cursor.load("wireless");

let l1 = l1parser.open();

// unordered object
let all_devs = l1.getall();
// get devnames listed by order
let all_devnames = l1.list();

/**
 * YWrt: C2000Pro+ (MT7981B, Wi-Fi 6) is HE only; Ultra/Max (MT7992, Wi-Fi 7)
 * use EHT. Keep the board check here so both share one generator.
 */
function is_proplus_board() {
    let b = trim(fs.readfile("/tmp/sysinfo/board_name") || "");

    if (!b)
        b = fs.readfile("/proc/device-tree/compatible") || "";

    return index(b, "hcmt,wt9174") >= 0 || index(b, "nradio,c2000pro") >= 0;
}

/**
 * Return the first-boot UCI defaults for one band.
 *
 * YWrt: the first-boot AP is WPA2-PSK with a fixed default key so the device
 * is never exposed as an open network. Users should change the key afterwards.
 *
 * @param {string} band - mtwifi band name: 2g, 5g, or 6g.
 * @returns {Object} Default htmode, htbsscoex, and ssid values.
 */
function get_band_defaults(band) {
    // Pro+ (MT7981B, Wi-Fi 6) is HE only; Ultra/Max (MT7992, Wi-Fi 7) use EHT.
    let proplus = is_proplus_board();

    if (band == "2g") {
        return { htmode: proplus ? "HE40" : "EHT40", htbsscoex: 1, ssid: "YWrt-2.4G" };
    } else if (band == "5g") {
        return { htmode: proplus ? "HE160" : "EHT160", htbsscoex: 0, ssid: "YWrt-5G" };
    } else {
        return { htmode: proplus ? "HE160" : "EHT160", htbsscoex: 0, ssid: "YWrt-6G" };
    }
}

// helper to batch setting properties
function set_section_options(config, section, values) {
    for (let k, v in values) {
        // uci.set(config, section, option, value)
        cursor.set(config, section, k, v);
    }
}

let need_commit = false;
let mtwifi_phys = {};

/**
 * YWRT r76: board MAC for one band on C2000Pro+ (hcmt,wt9174).
 *
 * The board MAC scheme lives in /usr/sbin/ywrt-wifi-mac: 2.4G = fac_mac+2,
 * 5G = fac_mac+3. This is the same helper ywrt-wifimac uses; gate it to the
 * pro+ board so Ultra/Max keep using their own factory MACs.
 */
function wifi_mac_for_band(band) {
    let b = trim(fs.readfile("/tmp/sysinfo/board_name") || "");
    if (!b)
        b = fs.readfile("/proc/device-tree/compatible") || "";

    if (index(b, "hcmt,wt9174") < 0 && index(b, "nradio,c2000pro") < 0)
        return null;
    if (band != "2g" && band != "5g")
        return null;

    let mac = read_pipe(`/usr/sbin/ywrt-wifi-mac ${band == "5g" ? 3 : 2}`);
    return length(mac) ? mac : null;
}
let mtwifi_paths = {};
let board = json(fs.readfile("/etc/board.json") || "{}");

// iter by ordered devnames, preventing vif disorder in UCI cfgs
for (let devname in all_devnames) {
    let cur_dev = all_devs[devname];
    let phy = driver.phy_from_ifname(cur_dev.main_ifname);

    if (phy) {
        mtwifi_phys[phy] = true;
        if (board.wlan?.[phy]?.path)
            mtwifi_paths[board.wlan[phy].path] = true;
    }

    // returns null if not exist
    let type = cursor.get("wireless", devname);

    // if node exists, skip
    if (type == "wifi-device") {
        continue;
    }

    let subidx = int(cur_dev.subidx);
    let band = cur_dev.band;
    if (!band || band == "nil") {
        /*
         * YWRT: MT7981 (Pro+) is DBDC and this driver loads DAT b1 for band0
         * and b0 for band1, so the first l1profile band (subidx 1) is the 5G
         * radio, not 2.4G. A live scan of one boot proves it: subidx 1 owns
         * rai0 and beacons "YWrt-5G" at 5745 MHz, subidx 2 owns ra0 and
         * beacons at 2422 MHz.
         *
         * Ultra/Max (MT7992) are the opposite: the stock DAT says b0.dat is
         * 2.4G (Channel=6, AP_MTK_MT7992_5040_2G) and b1.dat is 5G
         * (Channel=36, AP_MTK_MT7992_5040_5G), so subidx 1 (ra0) is 2g and
         * subidx 2 (rai0) is 5g. Labelling them the Pro+ way put hostapd on
         * 5G channels for the 2.4G radio (and vice versa): AP-ENABLED but no
         * beacon ever reached the air.
         */
        if (is_proplus_board())
            band = (subidx == 1) ? "5g" : "2g";
        else
            band = (subidx == 1) ? "2g" : "5g";
    }

    let defs = get_band_defaults(band);

    // create wifi-device node
    cursor.set("wireless", devname, "wifi-device");

    // call helper functions to batch set properties
    set_section_options("wireless", devname, {
        "type": "mtwifi",
        "band": band,
        "channel": "auto",
        "txpower": 100,
        "htmode": defs.htmode,
        "country": "CN",
        "mu_beamformer": 1,
        "noscan": defs.htbsscoex,
        "serialize": 1
    });

    // create wifi-iface node
    let iface_name = "default_" + devname;
    cursor.set("wireless", iface_name, "wifi-iface");

    // call helper functions to batch set properties
    let iface_opts = {
        "device": devname,
        "network": "lan",
        "mode": "ap",
        "ssid": defs.ssid,
        "encryption": "psk2",
        "key": "12345678"
    };

    /*
     * YWRT r76: put macaddr into the very commit that creates the section.
     * On a fresh overlay /etc/config/wireless is generated here inside the
     * 10-mtwifi-detect hotplug; ywrt-wifimac ensure_uci stamps it in a later
     * commit, and netifd can read the file in between and cache a wifi-iface
     * without macaddr. converter.uc then unsets MacAddress from the 5G band
     * DAT and rai0 falls back to 00:0c:43:26:60:00.
     */
    let band_mac = wifi_mac_for_band(band);
    if (band_mac)
        iface_opts.macaddr = band_mac;

    set_section_options("wireless", iface_name, iface_opts);

    need_commit = true;
}

let mac80211_devs = {};
cursor.foreach("wireless", "wifi-device", function(sec) {
    if (sec.type != "mac80211")
        return;

    if (!mtwifi_phys[sec.phy] && !mtwifi_paths[sec.path])
        return;

    mac80211_devs[sec[".name"]] = true;
});

let mac80211_ifaces = [];
cursor.foreach("wireless", "wifi-iface", function(sec) {
    if (!mac80211_devs[sec.device])
        return;

    push(mac80211_ifaces, sec[".name"]);
});

for (let iface in mac80211_ifaces) {
    cursor.delete("wireless", iface);
    need_commit = true;
}

for (let devname in mac80211_devs) {
    cursor.delete("wireless", devname);
    need_commit = true;
}

l1.close();

// commit in one shot
if (need_commit) {
    cursor.commit("wireless");
}
