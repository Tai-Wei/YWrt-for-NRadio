// SPDX-License-Identifier: GPL-3.0-only
'use strict';
'require view';
'require poll';
'require rpc';
'require uci';
'require ui';
'require turboacc.parts as parts';
'require turboacc.path as path';

const h = parts.h, txt = parts.txt, term = parts.term, number = parts.number;

const callStat = rpc.declare({ object: 'luci.accel', method: 'stat' });
const callRadios = rpc.declare({ object: 'luci.accel', method: 'radios', expect: { radios: [] } });
const callFeatures = rpc.declare({ object: 'luci.turboacc', method: 'getSystemFeatures' });
const callEngine = rpc.declare({ object: 'luci.turboacc', method: 'getFastPathStat' });
const callWanted = rpc.declare({ object: 'uci', method: 'get', params: [ 'config', 'section', 'option' ], expect: { value: '' } });
const callClients = rpc.declare({ object: 'iwinfo', method: 'assoclist', params: [ 'device' ], expect: { results: [] } });

const EVERY = 2;
const ENGINE_EVERY = 5;
const CLIENTS_EVERY = 8;
const SWITCH_WAIT = 15000;
const USB3 = 5000;
const BUSY = 90;
const LAST = 'turboacc.last-switch';

const ENGINE = { hw: 'mediatek_hnat', sw: 'flow_offloading', off: 'disabled' };
const ASKED = { mediatek_hnat: 'hw', flow_offloading: 'sw', disabled: 'off' };
const MODE = { hw: _('Hardware'), sw: _('Software'), off: _('No acceleration') };
const MODE_LONG = { hw: _('Hardware acceleration'), sw: _('Software acceleration'), off: _('No acceleration') };

const NOT_ON = { hw: _('Hardware acceleration did not start'), sw: _('Software acceleration did not start'), off: _('Acceleration was not turned off') };

const QDMA = 5, PDMA = 0;
const PORT = { 1: 'eth0', 2: 'eth1', 8: 'wifi', 9: 'wifi', 13: 'wifi' };

const T = {
	engine: [ _('Forwarding engine'), _('Who forwards the traffic. Hardware is MediaTek HNAT: the PPEs do it. Software is flow offloading: the CPU, on a shorter way. None: the CPU takes every step.') ],
	rate: [ _('Rate to bind at'), _('A connection is written into a PPE once it sends more packets a second (pps) than this. The smaller the number, the sooner it is accelerated.') ],
	count: [ _('Count accelerated traffic'), _('Writes the traffic a PPE forwards back to nf_conntrack, so that connection statistics include it. May cost a little speed.') ],
	cca: [ _('TCP congestion control'), _('Only for connections the router opens itself, not for traffic it forwards.') ]
};

const S = {
	mode: 'off', switching: null, present: false, stale: false, hook: null,
	entries: 0, ppe: [ 0, 0 ], flows: null, slow: null,
	modem: null, usbSlow: false, rate: null, cores: [], temp: null, wed: false,
	ports: {}, clients: null
};

const watchers = [];
const on = fn => { watchers.push(fn); fn(); };
const paint = () => watchers.forEach(fn => fn());

let prev = null, engine = null, wanted = null, features = {}, radios = [], canWrite = false, misses = 0, samples = 0;

function loadCss() {
	return fetch(L.resource('turboacc/accel.css') + '?v=' + L.env.resource_version).then(r => r.ok ? r.text() : '').then(text => {
		const sheet = new CSSStyleSheet();
		sheet.replaceSync(text);
		document.adoptedStyleSheets = document.adoptedStyleSheets.concat([ sheet ]);
	}).catch(() => {});
}

function tally(list) {
	const none = () => ({ wifi: 0, eth0: 0, eth1: 0 });
	const out = { down: none(), up: none(), other: [ 0, 0 ], slow: 0 };

	for (const e of list) {
		if (!e.bound)
			out.slow += e.num;
		else if (e.from === QDMA && PORT[e.to])
			out.down[PORT[e.to]] += e.num;
		else if (e.to === PDMA && PORT[e.from])
			out.up[PORT[e.from]] += e.num;
		else
			out.other[e.ppe] = (out.other[e.ppe] || 0) + e.num;
	}

	return out;
}

function currentMode() {
	if (S.hook)
		return 'hw';

	return engine && engine.type && engine.type !== 'MediaTek HNAT' ? 'sw' : 'off';
}

function lookAtEngine() {
	return Promise.all([
		L.resolveDefault(callEngine(), engine).then(e => { engine = e; }),
		L.resolveDefault(callWanted('turboacc', 'config', 'fastpath'), wanted).then(w => { wanted = w; })
	]);
}

function derive(now) {
	const hnat = now.hnat || {}, dt = prev ? (now.at - prev.at) / 1000 : 0;

	S.present = !!hnat.present;
	S.hook = hnat.enabled === true;
	S.entries = hnat.entries || 0;
	S.ppe = [ 0, 1 ].map(i => (hnat.ppe || [])[i] || 0);
	S.flows = hnat.flows ? tally(hnat.flows) : null;
	S.slow = S.flows ? S.flows.slow : null;
	S.mode = currentMode();

	S.modem = now.modem || null;
	S.usbSlow = !!(S.modem && S.modem.usb && S.modem.usb < USB3);
	S.ports = now.ports || S.ports;
	S.temp = now.temp;
	S.wed = !!now.wed;

	const old = prev && prev.modem, same = old && S.modem && old.ifname === S.modem.ifname;
	const rate = key => Math.max(0, S.modem[key] - old[key]) * 8 / dt / 1e6;
	S.rate = same && dt > 0 ? { down: rate('rx'), up: rate('tx') } : null;

	S.cores = (now.cores || []).map((c, i) => {
		const was = prev && prev.cores && prev.cores[i], total = was ? c[1] - was[1] : 0;
		return total > 0 ? Math.min(100, Math.max(0, (c[0] - was[0]) / total * 100)) : S.cores[i] || 0;
	});

	prev = now;
}

function countClients() {
	const band = { '5g': 'wifi5', '2g': 'wifi2' };
	const known = radios.filter(r => band[r.band]);

	if (!known.length)
		return Promise.resolve();

	return Promise.all(known.map(r => Promise.all(r.ifnames.map(n => L.resolveDefault(callClients(n), []))).then(lists => [ band[r.band], lists.reduce((sum, l) => sum + l.length, 0) ]))).then(counts => {
		S.clients = { wifi5: 0, wifi2: 0 };
		counts.forEach(([ name, n ]) => { S.clients[name] += n; });
	});
}

function refresh() {
	if (document.hidden)
		return Promise.resolve();

	const jobs = [ L.resolveDefault(callStat(), null) ];
	samples++;

	if (S.switching || samples % ENGINE_EVERY === 0)
		jobs.push(lookAtEngine());
	if (samples % CLIENTS_EVERY === 0)
		jobs.push(countClients());

	return Promise.all(jobs).then(([ now ]) => {
		misses = now && now.supported ? 0 : misses + 1;
		S.stale = misses >= 3;
		if (misses)
			return paint();

		const was = S.hook;
		derive(now);
		return was === S.hook ? paint() : lookAtEngine().then(() => { S.mode = currentMode(); paint(); });
	});
}

const setting = (name, fallback) => uci.get('turboacc', 'config', name) || fallback;
const wait = ms => new Promise(done => window.setTimeout(done, ms));

function complain(text) {
	ui.addNotification(null, h('p', {}, text), 'warning');
}

function notApplied(err) {
	complain(_('The settings could not be applied: %s').format(String(err && err.message || err).split('\n')[0]));
}

function apply(values) {
	for (const name in values)
		uci.set('turboacc', 'config', name, values[name]);

	return uci.save().then(() => uci.changes()).then(changes => {
		const waiting = Object.keys(changes || {}).filter(name => changes[name].length);

		if (waiting.some(name => name !== 'turboacc')) {
			ui.changes.renderChangeIndicator(changes);
			ui.changes.displayChanges();
			return false;
		}

		return waiting.length ? uci.apply(10).then(() => true) : true;
	});
}

const average = list => list.length ? list.reduce((a, b) => a + b, 0) / list.length : 0;
const snapshot = () => ({
	load: average(S.cores), peak: Math.max(0, ...S.cores),
	down: S.rate ? S.rate.down : null, up: S.rate ? S.rate.up : null, temp: S.temp
});

function lastSwitch() {
	try {
		const last = JSON.parse(window.localStorage.getItem(LAST));
		return last && MODE[last.from] && MODE[last.to] && last.before && (S.switching || last.to === S.mode) ? last : null;
	} catch (e) {
		return null;
	}
}

function fault() {
	const asked = ASKED[wanted];

	if (!asked || asked === S.mode)
		return null;

	return {
		level: 'warn', title: NOT_ON[asked], act: asked !== 'hw' && S.mode !== 'hw' ? hardwareOn() : null,
		sub: asked === 'hw' ? _('It is turned on in the settings, but the driver is not forwarding. Restart the router and look again')
			: _('Now in use: %s').format(MODE_LONG[S.mode])
	};
}

const settled = mode => S.mode === mode && wanted === ENGINE[mode];

function setMode(mode) {
	if (!canWrite || S.switching || (mode === S.mode && ENGINE[mode] === wanted))
		return;

	const from = S.mode, before = snapshot();
	const settle = until => refresh().then(() => settled(mode) || Date.now() > until ? null : wait(1000).then(() => settle(until)));

	S.switching = mode;
	paint();

	apply({ fastpath: ENGINE[mode] }).then(sent => !sent ? null : settle(Date.now() + SWITCH_WAIT).then(() => {
		if (S.mode !== mode)
			return complain(_('The mode did not change. It is still: %s').format(MODE_LONG[S.mode]));
		if (!settled(mode))
			return null;

		try { window.localStorage.setItem(LAST, JSON.stringify({ from, to: mode, before })); } catch (e) {}
	})).catch(notApplied).finally(() => {
		S.switching = null;
		paint();
	});
}

const hardwareOn = () => ({ text: _('Turn on hardware acceleration'), go: () => setMode('hw') });
const modemPage = () => ({ text: _('5G modem page'), href: L.url('admin/network/c2000-modem') });

function action(a) {
	if (!a || (a.go && !canWrite))
		return null;

	return a.href
		? h('a', { class: 'na-btn na-primary', href: a.href }, a.text)
		: h('button', { type: 'button', class: 'na-btn na-primary', on: { click: a.go } }, a.text);
}

function verdict() {
	if (S.stale)
		return { level: 'warn', title: _('No answer from the router'), sub: _('The numbers below are old. Trying again…') };
	if (S.switching)
		return { level: 'info', title: _('Switching…'), sub: _('Open connections are accelerated again afterwards') };
	if (!S.present)
		return { level: 'warn', title: _('Hardware acceleration is not available'), sub: _('The mtkhnat driver is not loaded, so the CPU forwards all traffic') };

	const f = fault();

	if (f)
		return f;
	if (S.mode === 'off')
		return { level: 'warn', title: _('Acceleration is off'), sub: _('The CPU forwards all traffic'), act: hardwareOn() };
	if (S.mode === 'sw')
		return { level: 'info', title: _('Software acceleration is on'), sub: _('The CPU forwards on a shorter way, the hardware is not used'), act: features.hasMEDIATEKHNAT ? hardwareOn() : null };
	if (S.usbSlow)
		return { level: 'warn', title: _('The 5G modem fell back to slow USB'), sub: _('It runs at %d Mbps instead of 5 Gbps, which holds downloads back').format(S.modem.usb), act: modemPage() };

	return {
		level: 'ok', title: _('Hardware acceleration works'),
		sub: _('PPE0 forwards %s entries, PPE1 %s').format(number(S.ppe[0]), number(S.ppe[1])) + (S.slow == null ? '' : _(', the CPU %s').format(number(S.slow)))
	};
}

function head() {
	const orb = h('span', { class: 'na-orb', 'aria-hidden': 'true' }), title = h('h2', { class: 'na-title' }), sub = h('div', { class: 'na-sub' }), act = h('div', { class: 'na-act' });
	const buttons = {}, seg = h('div', { class: 'na-seg', role: 'radiogroup', 'aria-label': T.engine[0] });
	let shown = null;

	const modes = [ 'hw', 'sw', 'off' ].filter(m => m !== 'sw' || features.hasFLOWOFFLOADING || S.mode === 'sw');

	for (const m of modes)
		seg.append(buttons[m] = h('button', { type: 'button', role: 'radio', on: { click: () => setMode(m) } }, MODE_LONG[m]));
	seg.classList.toggle('na-locked', !canWrite);

	on(() => {
		const v = verdict();

		orb.className = 'na-orb na-orb-' + v.level;
		txt(title, v.title);
		txt(sub, v.sub);
		if (shown !== v.title + !!v.act) {
			shown = v.title + !!v.act;
			parts.fill(act, action(v.act));
		}

		for (const m in buttons) {
			buttons[m].setAttribute('aria-checked', String((S.switching || S.mode) === m));
			buttons[m].disabled = !!S.switching || !canWrite;
		}
	});

	return h('div', { class: 'na-head' }, orb, h('div', { class: 'na-head-text', role: 'status' }, title, sub), act, h('div', { class: 'na-switch' }, term(...T.engine), seg));
}

const tile = (title, icon, body) => h('section', { class: 'na-tile' }, h('header', {}, parts.icon(icon), h('h3', { class: 'na-tile-title' }, title)), body);

function checks() {
	const wifiEntries = () => S.flows.down.wifi + S.flows.up.wifi;
	const rows = [
		[ T.engine[0], () => S.present && !S.switching && fault() ? [ 'bad', fault().title ]
			: S.mode === 'hw' ? [ 'ok', MODE_LONG.hw ]
			: S.mode === 'sw' ? [ 'info', MODE_LONG.sw ]
			: [ 'bad', _('Turned off'), { text: _('Turn on'), go: () => setMode('hw') } ] ],
		[ _('USB3 speed'), () => !S.modem ? [ 'bad', _('No 5G modem found'), modemPage() ]
			: !S.modem.usb ? [ 'info', _('Unknown') ]
			: S.usbSlow ? [ 'bad', _('Only %d Mbps').format(S.modem.usb), modemPage() ]
			: [ 'ok', _('%s Gbps').format(S.modem.usb / 1000) ] ],
		[ 'WED', () => !S.wed ? [ 'bad', _('Driver not loaded') ]
			: S.mode !== 'hw' ? [ 'info', _('Not used') ]
			: !S.flows ? [ 'ok', _('Loaded') ]
			: wifiEntries() ? [ 'ok', _('In use, %s entries').format(number(wifiEntries())) ]
			: [ 'info', _('No Wi-Fi traffic') ] ],
		[ _('Busiest core'), () => {
			const peak = Math.max(0, ...S.cores), full = peak > BUSY;
			return [ full ? 'bad' : 'ok', (full ? _('%d%%, almost full') : _('%d%%, room to spare')).format(Math.round(peak)) ];
		} ]
	].map(([ name, state ]) => ({ name, state, li: h('li'), value: h('span'), shown: null }));

	on(() => rows.forEach(row => {
		const [ level, text, act ] = row.state(), key = level + (act ? act.text : '');

		txt(row.value, text);
		if (key === row.shown)
			return;

		row.shown = key;
		row.li.className = level === 'bad' ? 'na-bad' : '';
		parts.fill(row.li, parts.icon(level === 'bad' ? 'warn' : level === 'ok' ? 'check' : 'info'), h('span', {}, row.name), row.value, action(act));
	}));

	return h('ul', { class: 'na-checks' }, rows.map(row => row.li));
}

function compare() {
	const box = h('div', { class: 'na-diff' }), percent = v => Math.round(v) + '%';
	const lines = [
		[ 'CPU', 'load', percent, 100 ], [ _('Busiest core'), 'peak', percent, 100 ],
		[ _('Download'), 'down', number ], [ _('Upload'), 'up', number ], [ _('Temperature'), 'temp', v => Math.round(v) + ' °C', 100 ]
	];
	let shown = null, rows = [];

	on(() => {
		const last = lastSwitch(), key = last ? last.from + last.to : 'none';

		if (key !== shown) {
			shown = key;
			if (!last) {
				rows = [];
				parts.fill(box, h('p', { class: 'na-empty' }, _('After you switch the mode, this compares CPU load, speed and temperature before and after.')));
				return;
			}

			rows = lines.map(([ name, field, format, max ]) => {
				const was = h('i', { class: 'na-was' }), now = h('i', { class: 'na-now' }), span = h('i', { class: 'na-span' }), before = h('span'), after = h('b');
				return { field, format, max, was, now, span, before, after, el: h('div', { class: 'na-diff-row' }, h('span', {}, name), h('div', { class: 'na-track' }, span, was, now), h('div', {}, before, ' → ', after)) };
			});
			parts.fill(box, h('div', { class: 'na-diff-key' }, h('span', {}, h('i'), _('Before: %s').format(MODE[last.from])), h('span', {}, h('i', { class: 'na-now' }), _('Now: %s').format(MODE[last.to]))), rows.map(r => r.el));
		}
		if (!last)
			return;

		const now = snapshot();

		rows.forEach(r => {
			const a = last.before[r.field], b = now[r.field], max = r.max || Math.max(a || 0, b || 0, 1) * 1.1;
			const x = v => Math.min(100, Math.max(0, v / max * 100));

			txt(r.before, a == null ? '—' : r.format(a));
			txt(r.after, b == null ? '—' : r.format(b));
			r.was.hidden = a == null;
			r.now.hidden = b == null;
			r.span.hidden = a == null || b == null;
			r.was.style.left = x(a) + '%';
			r.now.style.left = x(b) + '%';
			r.span.style.left = Math.min(x(a), x(b)) + '%';
			r.span.style.width = Math.abs(x(a) - x(b)) + '%';
		});
	});

	return box;
}

function settings() {
	const choices = (features.hasTCPCCA || '').split(/\s+/).filter(Boolean), current = setting('tcpcca', 'cubic');

	if (!choices.includes(current))
		choices.push(current);

	const rate = h('input', { type: 'number', class: 'cbi-input-text', min: 1, max: 30, step: 1, required: true, 'aria-label': T.rate[0] });
	const count = h('input', { type: 'checkbox', 'aria-label': T.count[0] });
	const cca = h('select', { class: 'cbi-input-select', 'aria-label': T.cca[0] }, choices.map(c => h('option', { value: c }, c)));

	const saved = () => [ setting('fastpath_mh_bind_rate', '30'), setting('fastpath_mh_update_nfct', '0'), setting('tcpcca', 'cubic') ];
	const read = () => [ rate.value, count.checked ? '1' : '0', cca.value ];
	const show = ([ r, c, a ]) => { rate.value = r; count.checked = c === '1'; cca.value = a; };
	let base = saved(), busy = false;

	const note = h('span'), undo = h('button', { type: 'button', class: 'na-btn' }, _('Undo')), save = h('button', { type: 'submit', class: 'na-btn na-primary' }, _('Save & Apply'));
	const bar = h('div', { class: 'na-save', hidden: true }, note, undo, save);
	const check = () => {
		bar.hidden = !busy && read().join() === base.join();
		undo.disabled = save.disabled = busy;
		txt(note, busy ? _('Applying…') : rate.validity.valid ? _('Not saved yet') : _('Enter a whole number from 1 to 30'));
	};

	const row = (t, control) => h('div', { class: 'na-row' }, term(...t), control);
	const hardware = h('fieldset', {}, row(T.rate, h('span', { class: 'na-unit' }, rate, 'pps')), row(T.count, count));
	const form = h('form', { class: 'na-form', novalidate: true }, hardware, row(T.cca, cca), bar);

	undo.addEventListener('click', () => { show(base); check(); });
	form.addEventListener('input', check);
	form.addEventListener('submit', ev => {
		ev.preventDefault();
		if (busy || !rate.validity.valid)
			return check();

		const next = read();
		busy = true;
		check();
		apply({ fastpath_mh_bind_rate: next[0], fastpath_mh_update_nfct: next[1], tcpcca: next[2] }).then(sent => { if (sent) base = next; })
			.catch(notApplied)
			.finally(() => { busy = false; check(); });
	});

	show(base);
	on(() => { hardware.disabled = !canWrite || S.mode !== 'hw'; cca.disabled = !canWrite; });

	return form;
}

return view.extend({
	load() {
		return L.resolveDefault(callStat(), null).then(first => {
			if (!first || !first.supported)
				return L.require('view.turboacc').then(() => new Promise(() => {}));

			return Promise.all([
				uci.load('turboacc'), loadCss(),
				L.resolveDefault(callFeatures(), {}).then(f => { features = f; }),
				lookAtEngine(),
				L.resolveDefault(callRadios(), []).then(r => { radios = r; }).then(countClients)
			]).then(() => derive(first));
		});
	},

	render() {
		canWrite = L.hasViewPermission() === true;

		const board = path.create(Object.keys(S.ports));
		const page = h('div', { class: 'na' }, head(), board.el, h('div', { class: 'na-cards' },
			tile(_('Checks'), 'check', checks()), tile(_('Before and after'), 'pulse', compare()), tile(_('Settings'), 'gear', settings())));

		on(() => board.update(S));
		poll.add(refresh, EVERY);

		return page;
	},

	handleSave: null,
	handleSaveApply: null,
	handleReset: null
});
