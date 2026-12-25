// SPDX-License-Identifier: GPL-3.0-only
'use strict';
'require baseclass';
'require turboacc.parts as parts';

const h = parts.h, txt = parts.txt, kind = parts.kind, term = parts.term;

const GAP = 1;
const RADIUS = 12;
const BELOW = 26;

function shift(points, off) {
	const p = points.filter((a, i) => !i || Math.hypot(a[0] - points[i - 1][0], a[1] - points[i - 1][1]) > .5);

	if (p.length < 2)
		return '';

	const dir = p.slice(1).map((b, i) => {
		const len = Math.hypot(b[0] - p[i][0], b[1] - p[i][1]);
		return { x: (b[0] - p[i][0]) / len, y: (b[1] - p[i][1]) / len };
	});
	const last = dir.length - 1;
	const cross = (u, v) => u.x * v.y - u.y * v.x;

	const q = p.map((a, i) => {
		const u = dir[Math.max(0, i - 1)], v = dir[Math.min(last, i)];
		const turn = i > 0 && i <= last && Math.abs(cross(u, v)) > .5;

		return turn
			? [ a[0] + off * (u.y + v.y), a[1] - off * (u.x + v.x) ]
			: [ a[0] + off * v.y, a[1] - off * v.x ];
	});

	let d = 'M' + q[0];

	for (let i = 1; i <= last; i++) {
		const u = dir[i - 1], v = dir[i], c = cross(u, v);

		if (Math.abs(c) < .5) {
			d += 'L' + q[i];
			continue;
		}

		const room = Math.min(Math.hypot(q[i][0] - q[i - 1][0], q[i][1] - q[i - 1][1]), Math.hypot(q[i + 1][0] - q[i][0], q[i + 1][1] - q[i][1]));
		const r = Math.max(1, Math.min(RADIUS + off * Math.sign(c), room / 2));

		d += `L${q[i][0] - u.x * r},${q[i][1] - u.y * r}A${r},${r} 0 0 ${c > 0 ? 1 : 0} ${q[i][0] + v.x * r},${q[i][1] + v.y * r}`;
	}

	return d + 'L' + q[last + 1];
}

function outline(l, t, r, b) {
	const c = 14;
	return `M${l + c},${t}H${r - c}Q${r},${t} ${r},${t + c}V${b - c}Q${r},${b} ${r - c},${b}H${l + c}Q${l},${b} ${l},${b - c}V${t + c}Q${l},${t} ${l + c},${t}Z`;
}

const across = (y, a, b) => [ [ a, y ], [ b, y ] ];
const down = (x, a, b) => [ [ x, a ], [ x, b ] ];

function wide(b) {
	const rail = b.wed.l - 27, low = b.usb.b + 28;
	const down1 = b.ppe0.b - 12, up1 = b.ppe1.t + 12;
	const slow = (box, y) => [ [ b.usb.r, b.first.y ], [ b.last.x, b.first.y ], [ b.last.x, low ], [ rail, low ], [ rail, y ], [ box.l, y ] ];

	return Object.assign({
		area: outline(b.cpu.l - 12, b.cpu.t - 12, b.steps.r + 12, b.steps.b + 12),
		modem: across(b.usb3.y, b.modem.r, b.usb3.l),
		usb: down(b.usb3.x, b.usb3.t, b.usb.b),
		gmac2: down(b.gmac2.l, b.usb.b, b.dma.t),
		ppe0: across(b.gmac2.b, b.dma.r, b.ppe0.l),
		ppe1: across(b.ppe1.y, b.dma.r, b.ppe1.l),
		wed: across(b.wed.y - BELOW / 2, b.ppe0.r, b.wed.l),
		gmac1d: across(down1, b.ppe0.r, b.gmac1.l),
		gmac1u: across(up1, b.ppe1.r, b.gmac1.l),
		slow0: slow(b.wed, b.wed.y + BELOW / 2),
		slow2: slow(b.gmac1, up1 + BELOW),
		wifi5: across(b.wifi5.y, b.wed.r, b.wifi5.l),
		wifi2: across(b.wifi2.y, b.wed.r, b.wifi2.l),
		eth1: across(b.eth1.y, b.gmac1.r, b.eth1.l)
	}, b.gmac0 && {
		gmac0: across(b.gmac0.y - BELOW / 2, b.ppe0.r, b.gmac0.l),
		slow1: slow(b.gmac0, b.gmac0.y + BELOW / 2),
		eth0: across(b.eth0.y, b.gmac0.r, b.eth0.l)
	});
}

function tall(b) {
	const left = b.chip.l + 12, right = b.chip.r - 13;
	const shared = (p, q) => (Math.max(p.l, q.l) + Math.min(p.r, q.r)) / 2;
	const out = (l, r, from, box) => {
		const lo = Math.max(l, box.l) + 10, hi = Math.min(r, box.r) - 10;

		if (hi >= lo)
			return down((lo + hi) / 2, from, box.t);

		const x = (l + r) / 2, y = box.t - 15;
		return [ [ x, from ], [ x, y ], [ box.x, y ], [ box.x, box.t ] ];
	};

	return Object.assign({
		area: outline(b.cpu.l - 7, b.cpu.t - 8, b.cpu.r + 7, b.usb.b + 8),
		modem: down(b.usb3.x, b.modem.b, b.usb3.t),
		usb: [ [ b.usb3.l, b.usb3.y ], [ left, b.usb3.y ], [ left, b.usb.y ], [ b.usb.l, b.usb.y ] ],
		gmac2: down(b.gmac2.r, b.usb.b, b.dma.t),
		ppe0: down(b.gmac2.r, b.dma.b, b.ppe0.t),
		ppe1: down(b.ppe1.x, b.dma.b, b.ppe1.t),
		wed: down(b.wed.x, b.ppe0.b, b.wed.t),
		gmac1d: down(shared(b.gmac1, b.ppe0), b.ppe0.b, b.gmac1.t),
		gmac1u: down(shared(b.gmac1, b.ppe1), b.ppe1.b, b.gmac1.t),
		slow0: [ [ b.last.r, b.last.y ], [ right, b.last.y ], [ right, b.ports.y ], [ b.ports.r, b.ports.y ] ],
		wifi5: out(b.wed.l, b.wed.x, b.wed.b, b.wifi5),
		wifi2: out(b.wed.x, b.wed.r, b.wed.b, b.wifi2),
		eth1: out(b.gmac1.l, b.gmac1.r, b.gmac1.b, b.eth1)
	}, b.gmac0 && {
		gmac0: down(b.gmac0.x, b.ppe0.b, b.gmac0.t),
		eth0: out(b.gmac0.l, b.gmac0.r, b.gmac0.b, b.eth0)
	});
}

const isNarrow = board => getComputedStyle(board).getPropertyValue('--narrow').trim() === '1';

function wires(board, boxes, names) {
	const area = h('~path', { class: 'na-area' });
	const svg = h('~svg', { class: 'na-wires', 'aria-hidden': 'true' }, area);
	const lanes = {};
	let narrow = false, order = '';

	for (const name of names) {
		const make = cls => h('~path', { class: cls });
		const one = lanes[name] = {
			halo: [ make('na-halo'), make('na-halo') ],
			line: [ make('na-line na-down'), make('na-line na-up') ],
			dots: [ make('na-dots na-down'), make('na-dots na-up') ]
		};

		one.g = h('~g', { class: 'na-lane', 'data-name': name }, one.halo, one.line[1], one.line[0], one.dots[1], one.dots[0]);
		svg.append(one.g);
	}

	board.prepend(svg);

	const shape = lane => {
		const v = lane.v, p = lane.p;

		lane.g.style.display = p && v ? '' : 'none';
		if (!p || !v)
			return;

		const width = [ v.d, v.u ].map(w => !w ? 0 : v.on ? Math.max(3, Math.round(w * (narrow ? .6 : 1) * 2) / 2) : 1.5);
		const both = width[0] && width[1];

		[ 0, 1 ].forEach(i => {
			const shown = width[i] && !(i && both && !v.on);
			const parts = [ lane.halo[i], lane.line[i], lane.dots[i] ];

			parts.forEach(e => { e.style.display = shown ? '' : 'none'; });
			if (!shown)
				return;

			const side = (i ? -1 : 1) * (narrow ? -1 : 1);
			const d = shift(p, both && v.on ? (GAP + width[i]) / 2 * side : 0);

			parts.forEach(e => e.setAttribute('d', d));
			lane.line[i].style.strokeWidth = width[i];
			lane.halo[i].style.strokeWidth = width[i] + 8;
		});
	};

	const draw = () => {
		if (!board.clientWidth)
			return;

		narrow = isNarrow(board);

		const o = board.getBoundingClientRect(), x = o.left + board.clientLeft, y = o.top + board.clientTop, b = {};

		for (const name in boxes) {
			const r = boxes[name].getBoundingClientRect();
			b[name] = { l: r.left - x, r: r.right - x, t: r.top - y, b: r.bottom - y, x: (r.left + r.right) / 2 - x, y: (r.top + r.bottom) / 2 - y };
		}

		const runs = (narrow ? tall : wide)(b);

		svg.setAttribute('width', board.clientWidth);
		svg.setAttribute('height', board.clientHeight);
		area.setAttribute('d', runs.area);

		for (const name in lanes) {
			lanes[name].p = runs[name] || null;
			shape(lanes[name]);
		}
	};

	new ResizeObserver(draw).observe(board);
	if (document.fonts)
		document.fonts.ready.then(draw);

	return {
		set(values) {
			for (const name in lanes) {
				const lane = lanes[name], v = values[name], key = [ v.k, v.on, v.d, v.u ].join();

				lane.v = v;
				lane.dots.forEach(e => { e.style.animationDuration = (v.t || .7) + 's'; });
				if (key === lane.key)
					continue;

				lane.key = key;
				lane.g.dataset.k = v.k;
				lane.g.classList.toggle('na-off', !v.on);
				shape(lane);
			}

			const level = names.map(n => !values[n].on ? 0 : values[n].k === 'cpu' ? 1 : 2), now = level.join('');

			if (now !== order) {
				order = now;
				[ 0, 1, 2 ].forEach(z => names.forEach((n, i) => { if (level[i] === z) svg.append(lanes[n].g); }));
			}
		}
	};
}

const STEPS = [
	{ name: _('Connection tracking'), tech: 'conntrack', modes: 'off', tip: _('Finds the connection a packet belongs to and updates its state.') },
	{ name: _('NAT'), tech: 'nf_nat', modes: 'off', tip: _('Swaps the public address and port for those of the device at home.') },
	{ name: _('Route lookup'), tech: 'fib_lookup', modes: 'off', tip: _('Looks up which interface the packet leaves by.') },
	{ name: _('Firewall'), tech: 'nftables', modes: 'off', tip: _('Compares the packet with the forwarding rules, one by one.') },
	{ name: _('Bridging'), tech: 'br-lan', modes: 'off', tip: _('Finds the port of br-lan the device is behind.') },
	{ name: _('Queueing'), tech: 'qdisc', modes: 'sw off', tip: _('Puts the packet in the send queue.') },
	{ name: _('Driver'), tech: 'driver', modes: 'sw off', tip: _('The driver of the port or the Wi-Fi: hands downloads to the hardware to send, takes in uploads.') }
];
const USB = { name: _('USB transfer'), tech: 'usbnet', tip: _('The CPU takes 5G packets from USB here and sends those for 5G out. The modem is on USB, so no mode can skip this step.') };

const step = (s, cls) => h('div', { class: 'na-step ' + (cls || '') }, term('%s (%s)'.format(s.name, s.tech), s.tip, s.name), h('span', { class: 'na-mono' }, s.tech));

const byCount = n => n > 0 ? Math.min(9, 2 + 1.55 * Math.log2(1 + n / 10)) : 0;
const byRate = mbps => Math.min(9, 3 + 1.1 * Math.log2(1 + mbps / 20));

function create(ports) {
	const wired = [ [ 'gmac0', 'eth0' ], [ 'gmac1', 'eth1' ] ].filter(([ , name ]) => ports.includes(name)), eth0 = ports.includes('eth0');
	const V = {}, box = {};
	const value = (name, cls) => V[name] = h('span', { class: cls });
	const card = (cls, ...kids) => h('div', { class: 'na-box ' + cls, 'data-k': 'end' }, kids);

	box.modem = card('na-modem', h('b', {}, 'MT5700M'), h('span', { class: 'na-wide' }, _('5G modem')), value('down'), value('up'));
	box.usb3 = card('na-usb3', term('USB3', _('The 5G modem is connected here. It normally runs at 5 Gbps; at 480 Mbps it holds downloads back.')), value('usb'));
	box.gmac2 = h('div', {}, term('GMAC2', _('A hand-over port inside the chip, named hnat in the system. The CPU passes 5G packets from USB to PPE0 through it. Downloads only.')), value('gmac2'));
	box.pdma = h('div', {}, term('PDMA', _('Moves packets between the chip and the CPU. A PPE rewrites the address of an upload, then the packet returns to the CPU here and leaves over USB.')), value('pdma'));
	box.dma = card('na-dma', box.gmac2, box.pdma);

	box.wed = card('na-wed', term('WED', _('Wireless Ethernet Dispatch. The PPE and the Wi-Fi chip exchange packets directly, without the CPU, in both directions.')), value('wedDown'), value('wedUp'));
	if (eth0)
		box.gmac0 = card('na-gmac0', term('GMAC0', _('The controller of port eth0. What comes in goes to PPE0.')), value('gmac0Down'), value('gmac0Up'));
	box.gmac1 = card('na-gmac1', term('GMAC1', _('The controller of port eth1. Downloads come from PPE0, uploads go to PPE1, so the two green lines lead to different engines.')), value('gmac1Down'), value('gmac1Up'));
	box.ports = h('div', { class: 'na-ports' }, box.wed, box.gmac0, box.gmac1);

	const engine = (i, tip, sources) => h('div', { class: 'na-ppe na-ppe' + i, 'data-k': 'idle' },
		h('div', { class: 'na-ppe-total' }, term('PPE' + i, tip), value('bound' + i, 'na-big'),
			h('span', {}, term(_('FOE table'), _('The forwarding table of a PPE. Each has its own, with room for %d entries.').format(32768), V['use' + i] = h('span')))),
		h('div', { class: 'na-ppe-from' }, sources.map(([ name, text ]) => V[name + 'Row'] = h('div', {}, text, V[name] = h('b')))));

	box.ppe0 = engine(0, eth0
			? _('Packet processing engine 0. Rewrites addresses and forwards in hardware: 5G downloads, Wi-Fi uploads and eth0 uploads.')
			: _('Packet processing engine 0. Rewrites addresses and forwards in hardware: 5G downloads and Wi-Fi uploads.'),
		[ [ 'from5g', _('5G download') ], [ 'fromWifi', _('Wi-Fi upload') ], eth0 && [ 'from-eth0', _('eth0 upload') ], [ 'other0', _('Other') ] ].filter(Boolean));
	box.ppe1 = engine(1, _('Packet processing engine 1. Only handles what comes in at port eth1, so it is empty while nothing is plugged in there. That is not a fault.'),
		[ [ 'from-eth1', _('eth1 upload') ], [ 'other1', _('Other') ] ]);

	const steps = STEPS.map(s => step(s));
	box.steps = h('div', { class: 'na-steps' }, steps);
	box.first = steps[0];
	box.last = steps[steps.length - 1];
	box.usb = step(USB, 'na-usb na-on');

	const cores = h('div', { class: 'na-cores' }), note = h('span');
	box.cpu = h('div', { class: 'na-cpu' }, term(_('CPU network stack'), _('What the Linux kernel does with a packet, in the order of a download; uploads take the same steps in a slightly different order. Hardware acceleration skips them all.'), 'CPU'), note, cores);

	const outs = [ [ 'wifi5', '5 GHz' ], [ 'wifi2', '2.4 GHz' ] ].concat(wired.map(([ , name ]) => [ name, name ]));
	outs.forEach(([ name, label ]) => { box[name] = card('na-out', h('b', {}, label), value(name)); });

	box.chip = h('div', { class: 'na-chip' }, box.cpu, box.steps, box.usb, box.usb3, box.dma, h('div', { class: 'na-ppes' }, box.ppe0, box.ppe1), box.ports);

	const legend = h('div', { class: 'na-legend' },
		[ [ 'hw', _('Done by hardware') ], [ 'cpu', _('Done by the CPU') ], [ 'idle', _('Not in use') ] ].map(([ k, t ]) => h('span', { 'data-k': k }, h('i'), t)),
		h('hr'),
		[ [ 72, _('Strong: download') ], [ 34, _('Pale: upload') ] ].map(([ m, t ]) => h('span', {}, h('i', { class: 'na-tone', style: `--m:${m}%` }), t)));

	const side = h('div', { class: 'na-side' }, box.modem, legend), right = h('div', { class: 'na-outs' }, outs.map(([ name ]) => box[name]));
	const board = h('div', { class: 'na-tile na-board' }, side, box.chip, right);

	const place = () => {
		const free = outs.map(([ name ]) => box[name]).concat(box.modem);

		if (!board.clientWidth || isNarrow(board)) {
			free.forEach(e => { e.style.cssText = ''; });
			return;
		}

		const rect = e => e.getBoundingClientRect(), top = rect(right).top;
		const put = (e, t, height) => { e.style.cssText = `position:absolute;left:0;right:0;top:${t - top}px;height:${height}px`; };
		const wed = rect(box.wed), usb3 = rect(box.usb3), half = (wed.height - 8) / 2;

		put(box.wifi5, wed.top, half);
		put(box.wifi2, wed.top + half + 8, half);
		wired.forEach(([ gmac, name ]) => { const g = rect(box[gmac]); put(box[name], g.top + g.height / 2 - 20, 40); });
		box.modem.style.top = usb3.top + usb3.height / 2 - 54 - rect(side).top + 'px';
	};
	new ResizeObserver(place).observe(board);

	const net = wires(board, box, [ 'slow0', 'slow1', 'slow2', 'modem', 'usb', 'gmac2', 'ppe0', 'ppe1', 'wed', 'gmac0', 'gmac1d', 'gmac1u', 'wifi5', 'wifi2', 'eth0', 'eth1' ].filter(name => eth0 || ![ 'slow1', 'gmac0', 'eth0' ].includes(name)));

	const count = n => n == null ? '—' : parts.number(n);
	const speed = v => v == null ? '—' : v >= 1000 ? _('%s Gbps').format(+(v / 1000).toFixed(1)) : _('%d Mbps').format(v);

	function update(s) {
		const hw = s.mode === 'hw', f = hw ? s.flows : null, engines = hw ? s.ppe : [ 0, 0 ];
		const known = f != null, n = (a, b) => !hw ? 0 : f ? f[a][b] : null;
		const total = a => !hw ? 0 : f ? f[a].wifi + f[a].eth0 + f[a].eth1 : null;
		const down5g = total('down'), up5g = total('up');
		const lines = { wifi5: s.clients && s.clients.wifi5, wifi2: s.clients && s.clients.wifi2 };
		const wifi = !s.clients || lines.wifi5 + lines.wifi2 > 0, link = name => !!s.ports[name] && s.ports[name].link;

		txt(V.down, s.modem ? _('Down %s Mbps').format(s.rate ? count(s.rate.down) : '—') : _('No modem'));
		txt(V.up, s.modem ? _('Up %s Mbps').format(s.rate ? count(s.rate.up) : '—') : '');
		txt(V.usb, s.modem ? speed(s.modem.usb) : '—');
		V.usb.classList.toggle('na-warn', s.usbSlow);

		txt(V.gmac2, _('Down: %s').format(count(down5g)));
		txt(V.pdma, _('Up: %s').format(count(up5g)));
		[ [ 'wed', 'wifi' ] ].concat(wired).forEach(([ port, key ]) => {
			txt(V[port + 'Down'], hw ? _('Down: %s').format(count(n('down', key))) : _('By CPU'));
			txt(V[port + 'Up'], hw ? _('Up: %s').format(count(n('up', key))) : '');
		});

		engines.forEach((bound, i) => {
			txt(V['bound' + i], count(bound));
			V['bound' + i].style.setProperty('--len', count(bound).length);
			txt(V['use' + i], bound ? _('%s%% used').format((bound / (s.entries || 32768) * 100).toFixed(1)) : _('empty'));
			kind(box['ppe' + i], bound ? 'hw' : 'idle');

			const other = f ? f.other[i] : 0;
			txt(V['other' + i], count(other));
			V['other' + i + 'Row'].hidden = !other;
		});
		txt(V.from5g, count(down5g));
		txt(V.fromWifi, count(n('up', 'wifi')));

		[ 'wifi5', 'wifi2' ].forEach(name => txt(V[name], lines[name] == null ? '—' : N_(lines[name], '%d device', '%d devices').format(lines[name])));
		wired.forEach(([ gmac, name ]) => {
			txt(V['from-' + name], count(n('up', name)));
			txt(V[name], link(name) ? speed(s.ports[name].speed) : _('No cable'));
			kind(box[gmac], hw ? link(name) ? 'hw' : 'idle' : 'end');
		});

		kind(box.dma, hw ? 'hw' : 'idle');
		kind(box.wed, hw ? wifi ? 'hw' : 'idle' : 'end');

		steps.forEach((e, i) => e.classList.toggle('na-on', STEPS[i].modes.split(' ').includes(s.mode)));
		if (cores.childElementCount !== s.cores.length)
			parts.fill(cores, s.cores.map((_v, i) => h('span', {}, 'CPU' + i, h('i'))));
		s.cores.forEach((v, i) => cores.children[i].lastChild.style.setProperty('--c', v || 0));
		txt(note, hw
			? s.slow == null ? _('Accelerated traffic skips these 7 steps')
				: _('%s entries skip these 7 steps, %s still take them').format(count(engines[0] + engines[1]), count(s.slow))
			: s.mode === 'sw' ? _('Takes 3 steps, skips 5') : _('Takes all 8 steps'));

		const fast = (d, u) => {
			const width = c => c === undefined ? 0 : known && hw ? byCount(c) : 3;
			const on = hw && (known ? (d || 0) + (u || 0) > 0 : engines[0] + engines[1] > 0);
			let dw = width(d), uw = width(u);

			if (!dw && !uw)
				d === undefined ? uw = 2 : dw = 2;

			return { k: 'hw', on, d: dw, u: uw, t: .7 };
		};
		const cpu = on => ({ k: 'cpu', on, d: hw ? 2.5 : 5, u: hw ? 2.5 : 5, t: hw ? 2.4 : s.mode === 'sw' ? 1.3 : 1.9 });
		const usb = { k: 'cpu', on: !!s.modem, d: s.usbSlow ? 3 : byRate(s.rate ? s.rate.down : 0), u: s.usbSlow ? 3 : byRate(s.rate ? s.rate.up : 0), t: s.usbSlow ? 1.8 : .7 };
		const slow = !hw || s.slow == null || s.slow > 0;
		const end = (on, d, u) => ({ k: hw ? 'hw' : 'cpu', on, d, u, t: hw ? .7 : 1.6 });
		const radio = name => end(lines[name] !== 0 && (!known || f.down.wifi + f.up.wifi > 0), 4, 4);
		const port = name => {
			const d = n('down', name), u = n('up', name);
			return hw && known ? fast(d, u) : end(link(name), 4, 4);
		};

		net.set({
			modem: usb, usb,
			gmac2: fast(down5g, up5g), ppe0: fast(down5g, known ? f.up.wifi + f.up.eth0 : null), ppe1: fast(undefined, n('up', 'eth1')),
			wed: fast(n('down', 'wifi'), n('up', 'wifi')), gmac0: fast(n('down', 'eth0'), n('up', 'eth0')),
			gmac1d: fast(n('down', 'eth1')), gmac1u: fast(undefined, n('up', 'eth1')),
			slow0: cpu(slow && wifi), slow1: cpu(slow && link('eth0')), slow2: cpu(slow && link('eth1')),
			wifi5: radio('wifi5'), wifi2: radio('wifi2'), eth0: port('eth0'), eth1: port('eth1')
		});
	}

	return { el: board, update };
}

return baseclass.extend({ create });
