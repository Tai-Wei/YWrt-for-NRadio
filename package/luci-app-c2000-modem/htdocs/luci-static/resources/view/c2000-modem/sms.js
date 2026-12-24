'use strict';
'require view';
'require rpc';
'require poll';
'require ui';

var callSmsInfo = rpc.declare({
	object: 'c2000-modem',
	method: 'smsinfo',
	expect: { }
});

var callSmsList = rpc.declare({
	object: 'c2000-modem',
	method: 'smslist',
	expect: { }
});

var callSmsRead = rpc.declare({
	object: 'c2000-modem',
	method: 'smsread',
	params: [ 'idx' ],
	expect: { }
});

var callSmsSend = rpc.declare({
	object: 'c2000-modem',
	method: 'smssend',
	params: [ 'number', 'text' ],
	expect: { }
});

var callSmsDel = rpc.declare({
	object: 'c2000-modem',
	method: 'smsdel',
	params: [ 'idx' ],
	expect: { }
});

var callSmsSwitch = rpc.declare({
	object: 'c2000-modem',
	method: 'smsswitch',
	params: [ 'enable' ],
	expect: { }
});

function clearEl(el) {
	while (el.firstChild)
		el.removeChild(el.firstChild);
}

function notice(text, kind) {
	var warn = (kind === 'warn');
	return E('div', {
		'style': 'padding:10px 12px;border-radius:4px;margin-bottom:10px;' +
			'border:1px solid ' + (warn ? 'rgba(255,193,7,0.6)' : 'rgba(0,123,255,0.35)') + ';' +
			'background:' + (warn ? 'rgba(255,193,7,0.14)' : 'rgba(0,123,255,0.08)')
	}, text);
}

function statText(s) {
	switch (Number(s)) {
		case 0: return '未读';
		case 1: return '已读';
		case 2: return '待发送';
		case 3: return '已发送';
		default: return '状态 ' + s;
	}
}

var GSM_ASCII_EXT = '[]{}^\\|~';
var GSM_EXTRA = '£¥èéùìòÇØøÅåΔΦΓΛΩΠΨΣΘΞÆæßÉ¤¡ÄÖÑÜ§¿äöñüà';

function smsStats(text) {
	var i, cp, chars = 0, septets = 0, gsm = true;

	for (i = 0; i < text.length; i++) {
		cp = text.charCodeAt(i);
		if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < text.length) {
			i++;
			chars++;
			gsm = false;
			continue;
		}
		chars++;
		if (!gsm)
			continue;
		if (cp === 10 || cp === 13) {
			septets += 1;
		} else if (cp >= 0x20 && cp <= 0x7E) {
			septets += (GSM_ASCII_EXT.indexOf(String.fromCharCode(cp)) >= 0) ? 2 : 1;
		} else if (cp > 0x7E && cp < 0x10000 && GSM_EXTRA.indexOf(String.fromCharCode(cp)) >= 0) {
			septets += 1;
		} else if (cp === 0x20AC) {
			septets += 2;
		} else {
			gsm = false;
		}
	}

	if (gsm)
		return { gsm: true, chars: chars, septets: septets, left: 160 - septets };
	return { gsm: false, chars: chars, units: text.length, left: 70 - text.length };
}

function preview(text, n) {
	var t = String(text || '').replace(/\s+/g, ' ').trim();
	if (t.length <= n)
		return t;
	return t.substring(0, n) + '…';
}

function groupKeyOf(m) {
	if (m.concat && Number(m.concat.total) > 1)
		return 'c|' + m.sender + '|' + m.concat.ref + '|' + m.concat.total;
	return 's|' + m.idx;
}

function buildGroups(list) {
	var map = {}, order = [], groups = [];

	(list || []).forEach(function(m) {
		var k = groupKeyOf(m);
		var isLong = !!(m.concat && Number(m.concat.total) > 1);
		var seq = isLong ? Number(m.concat.seq) : -1;

		if (!map[k]) {
			map[k] = {
				key: k, parts: [], allParts: [], idxs: [], seenSeq: {},
				sender: m.sender || '', scts: m.scts || '',
				concat: m.concat || null, stat: Number(m.stat || 0)
			};
			order.push(k);
		}
		map[k].allParts.push(m);
		map[k].idxs.push(m.idx);

		if (isLong && map[k].seenSeq[seq] !== undefined) {

		} else {
			if (isLong)
				map[k].seenSeq[seq] = map[k].parts.length;
			map[k].parts.push(m);
		}
		if (Number(m.stat) === 0)
			map[k].stat = 0;
		if (m.scts && (!map[k].scts || m.scts > map[k].scts))
			map[k].scts = m.scts;
	});

	order.forEach(function(k) {
		var g = map[k];

		g.parts.sort(function(a, b) {
			var sa = (a.concat && a.concat.seq) || 0;
			var sb = (b.concat && b.concat.seq) || 0;
			return sa - sb;
		});
		g.text = g.parts.map(function(p) { return p.text || ''; }).join('');
		g.isLong = !!(g.concat && Number(g.concat.total) > 1);
		g.missing = g.isLong ? Math.max(0, Number(g.concat.total) - g.parts.length) : 0;
		g.encoding = (g.parts[0] && g.parts[0].encoding) || '';
		groups.push(g);
	});

	groups.sort(function(a, b) {
		if (a.scts !== b.scts)
			return (b.scts || '') > (a.scts || '') ? 1 : -1;
		return (b.idxs[0] || 0) - (a.idxs[0] || 0);
	});
	return groups;
}

return view.extend({
	handleSaveApply: null,
	handleSave: null,
	handleReset: null,

	load: function() {
		return callSmsInfo().catch(function(e) {
			return { ok: false, supported: false, modem: false, msg: '读取短信能力失败：' + e };
		});
	},

	render: function(info) {
		var state = {
			info: info || {},
			messages: [],
			expanded: {},
			loading: false,
			sending: false,
			switching: false,
			listErr: '',
			mainBuilt: false
		};

		var capBox = E('div', {});
		var mainBox = E('div', {});
		var inboxBox = E('div', {});
		var refreshInbox = function() {};

		var doMarkRead = function(g) {
			var unread = (g.allParts || g.parts).filter(function(p) { return Number(p.stat) === 0; });

			if (!unread.length)
				return Promise.resolve();
			var chain = Promise.resolve();

			unread.forEach(function(p) {
				chain = chain.then(function() {
					return callSmsRead(String(p.idx)).then(function(r) {
						if (r && r.ok === true)
							p.stat = 1;
					}).catch(function() {});
				});
			});
			return chain.then(function() {
				g.stat = 1;
				renderInbox();
			});
		};

		var renderInbox = function() {
			var inf = state.info || {};
			var groups = buildGroups(state.messages);
			var unread = 0, i;

			clearEl(inboxBox);
			for (i = 0; i < groups.length; i++)
				if (groups[i].stat === 0)
					unread++;

			var head = E('div', {
				'style': 'display:flex;align-items:center;justify-content:space-between;flex-wrap:wrap;gap:8px;margin-bottom:8px'
			}, [
				E('div', {},
					'共 ' + state.messages.length + ' 条短信 · 未读 ' + unread + ' 条' +
					(inf.total ? ' · 模组存储 ' + (inf.used || 0) + '/' + inf.total : '')),
				E('button', {
					'class': 'btn cbi-button cbi-button-neutral',
					'click': function() { refreshInbox(); }
				}, '刷新')
			]);
			inboxBox.appendChild(head);

			if (state.listErr)
				inboxBox.appendChild(notice(state.listErr, 'warn'));

			if (state.loading && !state.messages.length) {
				inboxBox.appendChild(E('p', { 'class': 'cbi-value-description' }, '正在读取收件箱…'));
				return;
			}
			if (!groups.length) {
				inboxBox.appendChild(E('p', { 'class': 'cbi-value-description' }, '收件箱为空'));
				return;
			}

			var rows = [
				E('tr', { 'class': 'tr table-titles' }, [
					E('th', { 'class': 'th left', 'style': 'width:110px' }, '状态'),
					E('th', { 'class': 'th left', 'style': 'width:140px' }, '发件人'),
					E('th', { 'class': 'th left', 'style': 'width:170px' }, '时间'),
					E('th', { 'class': 'th left' }, '内容'),
					E('th', { 'class': 'th left', 'style': 'width:190px' }, '操作')
				])
			];

			groups.forEach(function(g) {
				var isOpen = !!state.expanded[g.key];
				var statTd = E('td', { 'class': 'td left' }, [
					E('span', {
						'style': g.stat === 0 ? 'font-weight:bold;color:#c92a2a' : 'opacity:0.75'
					}, statText(g.stat)),
					g.isLong ? E('div', { 'style': 'font-size:11px;opacity:0.75;margin-top:2px' },
						'长短信 ' + g.parts.length + '/' + g.concat.total) : ''
				]);

				var actions = [
					E('button', {
						'class': 'btn cbi-button cbi-button-neutral',
						'style': 'margin-right:4px',
						'click': function() {
							var open = !state.expanded[g.key];
							state.expanded[g.key] = open;
							if (open && g.stat === 0)
								doMarkRead(g);
							else
								renderInbox();
						}
					}, isOpen ? '收起' : '查看')
				];

				if (g.stat === 0) {
					actions.push(E('button', {
						'class': 'btn cbi-button cbi-button-neutral',
						'style': 'margin-right:4px',
						'click': function() {
							doMarkRead(g).then(function() {
								ui.addTimeLimitedNotification(null, E('p', {}, '已标为已读'), 5000, 'info');
							});
						}
					}, '标为已读'));
				}
				actions.push(E('button', {
					'class': 'btn cbi-button cbi-button-remove',
					'click': function() {
						if (!confirm('确定删除这条短信？' +
							(g.idxs.length > 1 ? '（长短信共 ' + g.idxs.length + ' 条分片）' : '') +
							'\n\n删除后不可恢复。'))
							return;
						callSmsDel(g.idxs.join(',')).then(function(r) {
							if (r && r.ok === true) {
								ui.addTimeLimitedNotification(null, E('p', {}, '已删除'), 5000, 'info');
								delete state.expanded[g.key];
							} else {
								ui.addNotification(null, E('p', {},
									'删除失败：' + ((r && r.msg) || '未知错误')), 'error');
							}
							return refreshInbox();
						}).catch(function(e) {
							ui.addNotification(null, E('p', {}, '删除出错：' + e), 'error');
						});
					}
				}, '删除'));

				rows.push(E('tr', { 'class': 'tr' }, [
					statTd,
					E('td', { 'class': 'td left' }, g.sender || '—'),
					E('td', { 'class': 'td left' }, g.scts || '—'),
					E('td', { 'class': 'td left' }, preview(g.text, 60)),
					E('td', { 'class': 'td left' }, actions)
				]));

				if (isOpen) {
					var meta = '发件人 ' + (g.sender || '—') + ' · 时间 ' + (g.scts || '—') +
						' · 编码 ' + (g.encoding || '—') +
						' · 模组索引 ' + g.idxs.join(',');
					if (g.isLong)
						meta += ' · 长短信 共 ' + g.concat.total + ' 条，已收到 ' + g.parts.length + ' 条' +
							(g.missing ? '（缺 ' + g.missing + ' 条分片）' : '');
					rows.push(E('tr', { 'class': 'tr' }, [
						E('td', { 'class': 'td left', 'colspan': 5 }, E('div', {
							'style': 'padding:8px 10px;border-radius:4px;background:rgba(127,127,127,0.08)'
						}, [
							E('div', { 'style': 'font-size:12px;opacity:0.75;margin-bottom:6px' }, meta),
							E('pre', {
								'style': 'margin:0;white-space:pre-wrap;word-break:break-all;font-family:inherit'
							}, g.text || '（无内容）')
						]))
					]));
				}
			});

			inboxBox.appendChild(E('table', { 'class': 'table' }, rows));
		};

		refreshInbox = function() {
			if (state.loading)
				return Promise.resolve();
			state.loading = true;
			return callSmsList().then(function(r) {
				state.loading = false;
				if (r && r.ok === true) {
					state.messages = r.messages || [];
					state.listErr = '';
				} else {
					state.listErr = '读取收件箱失败：' + ((r && r.msg) || '未知错误');
				}
				renderInbox();
				return callSmsInfo().then(function(inf) {
					applyInfo(inf, false);
				}).catch(function() {});
			}).catch(function(e) {
				state.loading = false;
				state.listErr = '读取收件箱出错：' + e;
				renderInbox();
			});
		};

		var buildMain = function(inf) {
			if (state.mainBuilt)
				return;
			state.mainBuilt = true;
			clearEl(mainBox);

			var numInput = E('input', {
				'type': 'text',
				'class': 'cbi-input-text',
				'style': 'width:100%;max-width:380px',
				'placeholder': '收件号码，如 13800138000 或 +8613800138000'
			});
			var textInput = E('textarea', {
				'class': 'cbi-input-textarea',
				'rows': 4,
				'style': 'width:100%;max-width:680px',
				'placeholder': '短信内容（中文最多 70 字；纯英文/数字最多 160 字）'
			});
			var counter = E('div', { 'style': 'margin-top:4px;font-size:12px;opacity:0.85' }, '');
			var sendBtn = E('button', {
				'class': 'btn cbi-button cbi-button-apply'
			}, '发送短信');

			var updateCounter = function() {
				var st = smsStats(textInput.value || '');
				var txt;

				if (st.gsm) {
					txt = st.chars + ' 字 · GSM7 编码（' + st.septets + '/160 位）' +
						(st.left >= 0 ? ' · 剩余 ' + st.left + ' 位' : ' · 超出 ' + (-st.left) + ' 位');
				} else {
					txt = st.chars + ' 字 · Unicode 编码（' + st.units + '/70 字）' +
						(st.left >= 0 ? ' · 剩余 ' + st.left + ' 字' : ' · 超出 ' + (-st.left) + ' 字');
				}
				counter.textContent = txt;
				counter.style.color = st.left < 0 ? '#c92a2a' : '';
			};

			var updateSendBtn = function() {
				var st = smsStats(textInput.value || '');
				var bad = state.sending || !(numInput.value || '').trim() ||
					!(textInput.value || '') || st.left < 0;

				if (bad)
					sendBtn.setAttribute('disabled', 'disabled');
				else
					sendBtn.removeAttribute('disabled');
				sendBtn.textContent = state.sending ? '发送中…' : '发送短信';
			};

			var doSend = function() {
				if (state.sending)
					return;
				var num = (numInput.value || '').trim();
				var text = textInput.value || '';
				var st = smsStats(text);

				if (!num) {
					ui.addNotification(null, E('p', {}, '请填写收件号码'), 'warning');
					return;
				}
				if (!text) {
					ui.addNotification(null, E('p', {}, '短信内容不能为空'), 'warning');
					return;
				}
				if (st.left < 0) {
					ui.addNotification(null, E('p', {}, '短信内容超出单条上限（中文最多 70 字，英文最多 160 字）'), 'warning');
					return;
				}
				state.sending = true;
				updateSendBtn();
				callSmsSend(num, text).then(function(r) {
					state.sending = false;
					if (r && r.ok === true) {
						ui.addTimeLimitedNotification(null, E('p', {}, '发送成功'), 5000, 'info');
						textInput.value = '';
						updateCounter();
					} else {
						ui.addNotification(null, E('p', {},
							'发送失败：' + ((r && r.msg) || '未知错误')), 'error');
					}
					updateSendBtn();
				}).catch(function(e) {
					state.sending = false;
					updateSendBtn();
					ui.addNotification(null, E('p', {}, '发送出错：' + e), 'error');
				});
			};

			numInput.addEventListener('input', updateSendBtn);
			textInput.addEventListener('input', function() {
				updateCounter();
				updateSendBtn();
			});
			sendBtn.addEventListener('click', doSend);

			mainBox.appendChild(E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, '发送短信'),
				E('div', { 'style': 'margin-bottom:8px' }, [
					E('div', { 'style': 'margin-bottom:4px' }, '收件号码'),
					numInput
				]),
				E('div', { 'style': 'margin-bottom:8px' }, [
					E('div', { 'style': 'margin-bottom:4px' }, '短信内容'),
					textInput,
					counter
				]),
				E('div', {}, [ sendBtn ])
			]));

			mainBox.appendChild(E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, '收件箱'),
				inboxBox
			]));

			updateCounter();
			updateSendBtn();
			renderInbox();
			refreshInbox();
		};

		var switchBox = function(inf) {
			var en = Number(inf.enabled) === 1;
			var imsTxt, chk;

			if (!en)
				imsTxt = '未开启';
			else if (Number(inf.cavims) !== 1)
				imsTxt = '模组尚未开启 IMS（AT+CAVIMS=0）';
			else
				imsTxt = Number(inf.ims) === 1 ? 'IMS 已注册' : 'IMS 未注册（注册需数秒；部分 SIM 卡不支持 IMS）';

			chk = E('input', { 'type': 'checkbox', 'id': 'c2000-sms-enable' });
			chk.checked = en;
			chk.disabled = !!state.switching;
			chk.addEventListener('change', function() {
				var want = chk.checked ? '1' : '0';

				if (state.switching) {
					chk.checked = en;
					return;
				}
				if (want === '1' && !confirm('开启短信后，模组会注册 IMS 来收发短信。\n' +
					'部分 SIM 卡开启短信后可能导致无法自动注册 5G 网络，请谨慎开启。\n\n确定开启？')) {
					chk.checked = false;
					return;
				}
				state.switching = true;
				chk.disabled = true;
				callSmsSwitch(want).then(function(r) {
					state.switching = false;
					if (r && r.ok === true) {
						ui.addTimeLimitedNotification(null, E('p', {},
							want === '1' ? '短信已开启，模组正在注册 IMS…' : '短信已关闭'), 5000, 'info');
					} else {
						ui.addNotification(null, E('p', {},
							'操作失败：' + ((r && r.msg) || '未知错误')), 'error');
					}
					return callSmsInfo().then(function(inf) {
						applyInfo(inf, true);
						if (want === '1')
							setTimeout(function() { checkCap(false); }, 5000);
					}).catch(function() {});
				}).catch(function(e) {
					state.switching = false;
					ui.addNotification(null, E('p', {}, '操作出错：' + e), 'error');
					checkCap(true);
				});
			});

			return E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, '短信功能开关'),
				E('label', { 'style': 'display:flex;align-items:center;gap:8px;cursor:pointer;font-weight:bold' }, [
					chk, '开启短信功能'
				]),
				E('div', { 'class': 'cbi-value-description', 'style': 'margin-top:6px' },
					'开启后模组才会注册 IMS 来收发短信（AT+CAVIMS=1）；关闭时不注册 IMS，也不收发短信。' +
					'部分 SIM 卡开启短信后可能导致无法自动注册 5G 网络，请谨慎开启。'),
				E('div', { 'style': 'margin-top:6px' },
					'当前状态：' + (en ? '已开启' : '已关闭') + ' · ' + imsTxt +
					' · 模组 AT 口 ' + (inf.port || '—'))
			]);
		};

		var applyInfo = function(inf, force) {
			if (!inf || !inf.ok)
				return;
			var prev = state.info || {};
			var changed = (!!prev.supported !== !!inf.supported) ||
				(!!prev.modem !== !!inf.modem) ||
				(Number(prev.enabled) !== Number(inf.enabled)) ||
				(Number(prev.cavims) !== Number(inf.cavims)) ||
				(Number(prev.ims) !== Number(inf.ims)) ||
				(prev.port || '') !== (inf.port || '');

			state.info = inf;
			if (force || changed)
				renderCap();
		};

		var renderCap = function() {
			var inf = state.info || {};

			clearEl(capBox);
			capBox.appendChild(E('h2', {}, '短信'));

			if (!inf.supported) {
				clearEl(mainBox);
				state.mainBuilt = false;
				capBox.appendChild(E('div', { 'class': 'cbi-section' }, [
					notice(inf.msg || '当前设备没有 5G 模组短信通道（仅 5G 模组支持短信）', 'warn')
				]));
				return;
			}
			if (!inf.modem) {
				clearEl(mainBox);
				state.mainBuilt = false;
				capBox.appendChild(E('div', { 'class': 'cbi-section' }, [
					notice('未检测到 5G 模组（AT 口不可用），暂时无法收发短信。请确认 5G 模组已上电并完成枚举。', 'warn'),
					E('button', {
						'class': 'btn cbi-button cbi-button-action',
						'click': function() { checkCap(true); }
					}, '重新检测')
				]));
				return;
			}

			capBox.appendChild(switchBox(inf));

			if (Number(inf.enabled) === 1) {
				buildMain(inf);
			} else {
				clearEl(mainBox);
				state.mainBuilt = false;
				state.messages = [];
				state.listErr = '';
				state.expanded = {};
				capBox.appendChild(E('div', { 'class': 'cbi-section' }, [
					notice('短信功能未开启。打开上面的开关并注册 IMS 后，才能查看收件箱和发送短信。', 'info')
				]));
			}
		};

		var checkCap = function(force) {
			return callSmsInfo().then(function(inf) {
				applyInfo(inf, force);
			}).catch(function() {});
		};

		renderCap();

		poll.add(function() {
			if (!state.info || !state.info.supported)
				return Promise.resolve();
			if (!state.info.modem)
				return checkCap(false);
			if (state.switching)
				return Promise.resolve();
			if (Number(state.info.enabled) === 1 && !state.sending && !state.loading)
				return refreshInbox();
			return checkCap(false);
		}, 30);

		return E('div', {}, [ capBox, mainBox ]);
	}
});
