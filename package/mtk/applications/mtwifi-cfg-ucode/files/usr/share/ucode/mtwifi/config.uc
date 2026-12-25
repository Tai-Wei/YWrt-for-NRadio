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

import * as fs from 'fs';
import * as uci from 'uci';
import * as datconf from 'datconf';
import { log } from 'mtwifi.utils';
import * as driver from 'mtwifi.driver';
import * as converter from 'mtwifi.converter';

// YWrt: C2000Pro+ (hcmt,wt9174 / nradio,c2000pro) only.
function is_proplus_board() {
	let b = trim(fs.readfile("/tmp/sysinfo/board_name") || "");

	if (!b)
		b = fs.readfile("/proc/device-tree/compatible") || "";

	return index(b, "hcmt,wt9174") >= 0 || index(b, "nradio,c2000pro") >= 0;
}

/**
 * Apply one radio's UCI projection to its band DAT and runtime interfaces.
 *
 * Hostapd/wpa_supplicant own AP/STA attach; this function only opens the
 * driver anchor needed for band DAT read and ApCli exposure. Physical-device
 * keys and whole-card module reload are outside this per-radio path.
 *
 * @param {Object} uci_cfg - netifd wireless payload for current radio.
 * @param {Object} all_devs - L1 device map.
 * @returns {boolean} true when DAT/runtime setup completed.
 */

// YWrt: sibling band devices that share this card (same L1 INDEX).
function card_peer_devs(cur_dev, all_devs) {
	let out = [];

	for (let devname, dev in all_devs) {
		if (dev.main_ifname && dev.main_ifname != cur_dev.main_ifname &&
		    dev.INDEX == cur_dev.INDEX && dev.subidx != cur_dev.subidx)
			push(out, dev);
	}

	return out;
}

// YWrt: sibling band device sharing this card (same L1 INDEX).
function peer_band_dev(cur_dev, all_devs) {
	for (let devname, dev in all_devs) {
		if (dev.main_ifname && dev.main_ifname != cur_dev.main_ifname &&
		    dev.INDEX == cur_dev.INDEX && dev.subidx != cur_dev.subidx)
			return { name: devname, dev: dev };
	}

	return null;
}

// YWrt: UCI channel of the sibling band ("auto" or number).
function peer_band_channel(cur_dev, all_devs) {
	let peer = peer_band_dev(cur_dev, all_devs);

	if (!peer)
		return null;

	return uci.cursor().get("wireless", peer.name, "channel");
}

export function setup(uci_cfg, all_devs) {
	// check prerequisites for driver setup
	if (!driver.is_kmod()) return false;

	// get current dev name
	let cur_devname = uci_cfg.device;
	// get current dev object by dev name
	let cur_dev = all_devs[cur_devname];

	/*****    UCI CFG => DAT CFG   *******/
	if (!cur_dev.profile_path) {
		log.error(`[Main] Profile not found for ${cur_devname}`);
		return false;
	}

	let ctx = datconf.open(cur_dev.profile_path);
	if (!ctx) {
		log.error(`[Main] Unable to open profile path for ${cur_devname}`);
		return false;
	}
	// UCI config ==> DAT apply plan
	let peer_chan = is_proplus_board() ? peer_band_channel(cur_dev, all_devs) : null;
	let dat_update = converter.convert(uci_cfg, peer_chan);

	/*****       SETTING VIFS     *******/

	let cur_vif_inited = driver.is_vif_inited(cur_dev.main_ifname);

	/*
	 * YWRT: mt_wifi parses the band DAT (and re-merges DBDC_card0.dat) only in
	 * mt_wifi_open(), which runs when VIRTUAL_IF_NUM drops to 0 and a main VIF
	 * is brought up again. Cycling the changed band alone never reaches that
	 * state, so a live apply kept the old SSID on air until the next reboot.
	 * For a live reconfiguration (this band was already initialised) cycle the
	 * whole card: park both main VIFs here, bring them back up after the DAT
	 * commit, 5G (lower subidx) first - the order the driver boots in.
	 */
	let card_reload = is_proplus_board() && cur_vif_inited;
	let card_peers = [];

	if (card_reload) {
		for (let peer in card_peer_devs(cur_dev, all_devs)) {
			if (driver.get_vif_status(peer.main_ifname)) {
				push(card_peers, peer);
				driver.ifdown(peer.main_ifname);
			}
		}
	}

	let vifs = driver.scan_related_vifs(cur_dev);
	log.debug(`[Main] UP vifs related to ${cur_devname}: ${vifs}`);
	for (let vif in vifs) driver.ifdown(vif);

	// Apply explicit deletions first; keys absent from both lists stay untouched.
	for (let key in dat_update.unset)
		ctx.unset(key);
	ctx.merge(dat_update.values);
	ctx.commit();
	ctx.close();
	system("sync");

	/*
	 * YWRT: the Pro+ DBDC merge joins both band profiles into a single
	 * "Channel=<2G token>;<5G token>" pair. netifd only configures the radio
	 * that changed, so the sibling band's stored token would stay stale;
	 * write the sibling profile's Channel token as well.
	 */
	if (is_proplus_board()) {
		let peer = peer_band_dev(cur_dev, all_devs);

		if (peer) {
			let peer_chan = uci.cursor().get("wireless", peer.name, "channel");
			let peer_tok = converter.dbdc_peer_channel(uci_cfg.config, peer_chan);

			if (peer_tok != null && peer.dev.effective_profile_path) {
				let pctx = datconf.open(peer.dev.effective_profile_path);

				if (pctx) {
					pctx.merge({ Channel: peer_tok });
					pctx.commit();
					pctx.close();
					system("sync");
				} else {
					log.warn(`[Main] Unable to open sibling profile ${peer.dev.effective_profile_path}`);
				}
			}
		}
	}

	/*
	 * Pro+ (MT7981B mt_wifi) must always bring the main VIF up: the driver
	 * builds its beacon only from wdev_do_linkup -> BCN_UPDATE_INIT, so gating
	 * on is_vif_inited() left the AP switched off after every boot. Ultra/Max
	 * (MT7992) keep the stock behaviour: initialize once, then let hostapd
	 * start the AP.
	 */
	if (card_reload) {
		let up_devs = [ cur_dev ];
		for (let peer in card_peers) push(up_devs, peer);
		if (length(up_devs) > 1 && int(up_devs[1].subidx) < int(up_devs[0].subidx)) {
			let swap = up_devs[0];
			up_devs[0] = up_devs[1];
			up_devs[1] = swap;
		}
		log.notice(`[Main] DAT reload: cycling card for ${cur_devname}`);
		for (let dev in up_devs)
			driver.init_main_vif(dev.main_ifname);
	} else if (is_proplus_board() || !cur_vif_inited) {
		driver.init_main_vif(cur_dev.main_ifname);
	}

	return true;
};

/**
 * Bring down mtwifi runtime interfaces for one radio or all radios.
 *
 * @param {string|null} cur_devname - L1 device name; null tears down all.
 * @param {Object} all_devs - L1 device map.
 */
export function down(cur_devname, all_devs) {
	if(cur_devname) {
		let cur_dev = all_devs[cur_devname];
		let vifs = driver.scan_related_vifs(cur_dev);
		for (let vif in vifs) driver.ifdown(vif);
	} else {
		// loop to DOWN all
		for (let devname, dev in all_devs){
			let vifs = driver.scan_related_vifs(dev);
			for (let vif in vifs) driver.ifdown(vif);
		}
	}
};
