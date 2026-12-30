'use strict';
'require view';
'require rpc';
'require poll';
'require ui';

var callStatus = rpc.declare({
	object: 'luci.ywrt-ota',
	method: 'status',
	expect: {}
});

var callCheck = rpc.declare({
	object: 'luci.ywrt-ota',
	method: 'check',
	expect: {}
});

var callDownload = rpc.declare({
	object: 'luci.ywrt-ota',
	method: 'download',
	expect: {}
});

var callFlash = rpc.declare({
	object: 'luci.ywrt-ota',
	method: 'flash',
	params: [ 'mode' ],
	expect: {}
});

function fmtBytes(n) {
	n = Number(n) || 0;
	if (n >= 1048576)
		return (n / 1048576).toFixed(1) + ' MB';
	if (n >= 1024)
		return (n / 1024).toFixed(0) + ' KB';
	return n + ' B';
}

function msgOf(r) {
	return (r && (r.message || r.error)) || '未知错误';
}

var BOARD_NAMES = {
	'hcmt,wt9174': 'NRadio C2000 Pro+',
	'nradio,c2000pro': 'NRadio C2000 Pro+',
	'nradio,wt9500': 'NRadio C2000 Ultra',
	'hcmt,wt9500': 'NRadio C2000 Ultra',
	'nradio,wt9303': 'NRadio C2000 Max',
	'hcmt,wt9303': 'NRadio C2000 Max'
};

function boardName(b) {
	return BOARD_NAMES[b] || b || '未知';
}

function verCmp(a, b) {
	var pa = String(a || '').split('.'), pb = String(b || '').split('.');
	for (var i = 0; i < Math.max(pa.length, pb.length); i++) {
		var x = parseInt(pa[i], 10) || 0, y = parseInt(pb[i], 10) || 0;
		if (x !== y)
			return x > y ? 1 : -1;
	}
	return 0;
}

function busyPhase(p) {
	return p == 'downloading' || p == 'verifying' || p == 'flashing';
}

return view.extend({
	handleSaveApply: null,
	handleSave: null,
	handleReset: null,

	load: function() {
		return callStatus().catch(function() { return {}; });
	},

	render: function(initial) {
		var state = {
			st: initial || {},
			check: (initial && initial.check) || null,
			keep: false,
			checking: false,
			started: false,
			flashStarted: false
		};

		var infoBox = E('div', {});
		var actionBox = E('div', {});
		var checkMsg = E('div', { style: 'margin:8px 0' }, '');
		var progressBox = E('div', { style: 'margin:10px 0' }, '');
		var resultBox = E('div', { style: 'margin:10px 0' }, '');
		var lastSig = '';

		var btnCheck = E('button', {
			'class': 'btn cbi-button cbi-button-action',
			'click': function() { doCheck(); }
		}, '检测更新');

		actionBox.appendChild(E('div', { style: 'margin:10px 0' }, [ btnCheck ]));
		actionBox.appendChild(checkMsg);

		var renderInfo = function() {
			var st = state.st;
			while (infoBox.firstChild)
				infoBox.removeChild(infoBox.firstChild);
			infoBox.appendChild(E('table', { 'class': 'table' }, [
				E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td left', style: 'width:30%' }, '设备型号'),
					E('td', { 'class': 'td left' }, boardName(st.board))
				]),
				E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td left' }, '当前版本'),
					E('td', { 'class': 'td left' }, st.current || '未知')
				]),
				E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td left' }, '设备 MAC'),
					E('td', { 'class': 'td left' }, st.mac || '未知')
				])
			]));
		};

		var renderProgress = function() {
			var st = state.st, p = st.phase || 'idle';
			while (progressBox.firstChild)
				progressBox.removeChild(progressBox.firstChild);
			if (p == 'downloading') {
				var got = Number(st.got) || 0, size = Number(st.size) || 0;
				var pct = size > 0 ? Math.floor(got * 100 / size) : 0;
				progressBox.appendChild(E('div', { 'class': 'alert-message', style: 'margin:6px 0' },
					'正在下载固件… ' + fmtBytes(got) + ' / ' + fmtBytes(size) + '（' + pct + '%）'));
				progressBox.appendChild(E('progress', { max: 100, value: pct, style: 'width:320px;height:14px' }, ''));
			}
			else if (p == 'verifying') {
				progressBox.appendChild(E('div', { 'class': 'alert-message', style: 'margin:6px 0' },
					'正在校验固件（SHA256 与镜像检查）…'));
			}
			else if (p == 'ready' && st.verified) {
				progressBox.appendChild(E('div', { 'class': 'alert-message', style: 'margin:6px 0' },
					'固件已下载并通过校验，准备升级。'));
			}
			else if (p == 'flashing') {
				progressBox.appendChild(E('div', { 'class': 'alert-message warning', style: 'margin:6px 0' },
					'正在刷写固件并重启设备… 约 1-2 分钟，请勿断电。重启后请重新登录刷新本页。'));
			}
			else if (p == 'error') {
				progressBox.appendChild(E('div', { 'class': 'alert-message warning', style: 'margin:6px 0' },
					'升级失败：' + (st.message || '未知错误')));
			}
		};

		var doFlash = function() {
			if (state.flashStarted)
				return;
			state.flashStarted = true;
			var mode = state.keep ? 'keep' : 'clean';
			callFlash(mode).then(function(r) {
				if (r && r.ok === false) {
					state.flashStarted = false;
					progressBox.appendChild(E('div', { 'class': 'alert-message warning' },
						'无法开始升级：' + msgOf(r)));
				}
			}).catch(function() {
			});
		};

		var onUpgrade = function() {
			if (state.checking || !state.check || state.check.ok !== true || state.check.update !== true)
				return;
			if (busyPhase(state.st.phase))
				return;
			var modeTxt = state.keep
				? '保留配置（Wi-Fi / 网络 / 密码等保留）'
				: '清空配置（Wi-Fi / 网络 / 密码等恢复默认）';
			if (!window.confirm('确认升级到 ' + state.check.version + ' ？\n\n升级方式：' + modeTxt +
				'\n\n设备将自动下载、校验并刷写固件，完成后自动重启。'))
				return;
			state.started = true;
			state.flashStarted = false;
			callDownload().then(function(r) {
				if (r && r.ok === false)
					progressBox.appendChild(E('div', { 'class': 'alert-message warning' },
						'启动下载失败：' + msgOf(r)));
			}).catch(function(e) {
				progressBox.appendChild(E('div', { 'class': 'alert-message warning' },
					'启动下载失败：' + e));
			});
		};

		var renderCheck = function() {
			var chk = state.check;
			while (resultBox.firstChild)
				resultBox.removeChild(resultBox.firstChild);
			if (state.checking) {
				checkMsg.textContent = '正在检测更新…';
				return;
			}
			if (!chk) {
				checkMsg.textContent = '';
				return;
			}
			if (chk.ok === false) {
				checkMsg.textContent = '';
				resultBox.appendChild(E('div', { 'class': 'alert-message warning', style: 'margin:6px 0' },
					'检测失败：' + msgOf(chk)));
				return;
			}
			if (!chk.update) {
				var curV = state.st.current || chk.current || '';
				var srcV = chk.version || '';
				if (srcV && curV && verCmp(curV, srcV) > 0)
					checkMsg.textContent = '当前版本（' + curV + '）比更新源最新版本（' + srcV + '）新，无需升级。';
				else
					checkMsg.textContent = '当前已是最新版本（' + (srcV || curV) + '）。';
				return;
			}

			checkMsg.textContent = '';
			var p = state.st.phase || 'idle';
			if (busyPhase(p)) {
				checkMsg.textContent = '正在升级到 ' + (chk.version || '') + '…';
				return;
			}

			var items = [];
			items.push(E('h4', { style: 'margin:0 0 6px' },
				'发现新版本 ' + (chk.version || '') + '（当前 ' + (chk.current || state.st.current || '') + '）'));
			if (chk.released)
				items.push(E('div', { style: 'color:#666;margin-bottom:8px' }, '发布日期：' + chk.released));

			var changes = chk.changes || [];
			if (changes.length) {
				var blocks = [];
				changes.forEach(function(c) {
					blocks.push(E('div', { style: 'margin:6px 0' }, [
						E('strong', {}, '版本 ' + (c.version || '') + (c.released ? '（' + c.released + '）' : '')),
						E('ul', { style: 'margin:4px 0 0 18px' },
							(c.notes || []).map(function(n) { return E('li', {}, n); }))
					]));
				});
				items.push(E('div', { style: 'margin:8px 0' }, blocks));
			}
			else if (chk.notes && chk.notes.length) {
				items.push(E('ul', { style: 'margin:4px 0 8px 18px' },
					chk.notes.map(function(n) { return E('li', {}, n); })));
			}

			items.push(E('div', { style: 'margin:8px 0;color:#666' },
				'固件：' + (chk.file || '') + '（' + fmtBytes(chk.size) + '）' +
				(chk.sha256 ? '，SHA256 ' + String(chk.sha256).slice(0, 16) + '…' : '')));

			var cb = E('input', { type: 'checkbox', id: 'ywrt-ota-keep', style: 'vertical-align:middle' });
			cb.checked = !!state.keep;
			cb.addEventListener('change', function() { state.keep = cb.checked; });
			items.push(E('label', { 'for': 'ywrt-ota-keep', style: 'display:block;margin:10px 0' }, [
				cb, ' 保留配置（不勾选 = 清空配置，Wi-Fi、网络、密码等全部恢复默认）'
			]));

			var ready = (p == 'ready' && state.st.verified);
			items.push(E('div', { style: 'margin-top:8px' }, [
				E('button', {
					'class': 'btn cbi-button cbi-button-apply',
					'click': function() { ready ? doFlash() : onUpgrade(); }
				}, ready ? '开始升级' : '下载并升级'),
				' ',
				E('button', {
					'class': 'btn cbi-button',
					'click': function() { state.check = null; renderCheck(); }
				}, '取消')
			]));
			items.push(E('div', { style: 'margin-top:8px;color:#666;font-size:90%' },
				'提示：升级前建议先在「系统 → 备份/升级」导出配置备份。刷写完成后设备自动重启（约 1-2 分钟）。'));

			resultBox.appendChild(E('div', { 'class': 'cbi-section', style: 'margin:8px 0' }, items));
		};

		var updateControls = function() {
			btnCheck.disabled = state.checking || busyPhase(state.st.phase);
			btnCheck.style.opacity = btnCheck.disabled ? '0.5' : '';
		};

		var applyStatus = function(st) {
			if (!st || st.ok === false)
				return;
			state.st = st;
			if (st.check && !state.check)
				state.check = st.check;
			var sig = [
				st.phase, st.got, st.size, st.verified, st.current, st.mac, st.board, st.error,
				state.check ? ((state.check.update ? '1' : '0') + ':' + (state.check.version || '') + ':' + (state.check.ok ? '1' : '0')) : '-'
			].join('|');
			if (sig === lastSig)
				return;
			lastSig = sig;
			renderInfo();
			renderProgress();
			renderCheck();
			updateControls();
			if (state.started && !state.flashStarted && st.phase == 'ready' && st.verified)
				doFlash();
		};

		var doCheck = function() {
			if (state.checking || busyPhase(state.st.phase))
				return;
			state.checking = true;
			state.check = null;
			state.started = false;
			state.flashStarted = false;
			renderCheck();
			updateControls();
			checkMsg.textContent = '正在检测更新…';
			callCheck().then(function(r) {
				state.checking = false;
				state.check = (r && typeof r === 'object') ? r : { ok: false, message: '检测失败' };
				renderCheck();
				updateControls();
				return callStatus().then(applyStatus).catch(function() {});
			}).catch(function(e) {
				state.checking = false;
				state.check = { ok: false, message: '检测失败：' + e };
				renderCheck();
				updateControls();
			});
		};

		renderInfo();
		renderProgress();
		renderCheck();
		updateControls();

		poll.add(function() {
			return callStatus().then(function(st) {
				applyStatus(st);
				return st;
			}).catch(function() { return null; });
		}, 2);

		return E('div', { 'class': 'cbi-map', id: 'ywrt-ota' }, [
			E('h2', { 'class': 'cbi-map-title' }, '在线升级'),
			E('div', { 'class': 'cbi-map-descr' },
				'从更新服务器检测新版本固件，自动下载、校验并刷写。默认不保留配置，可在升级前勾选「保留配置」。'),
			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, '本机信息'),
				infoBox,
				actionBox,
				progressBox,
				resultBox
			])
		]);
	}
});
