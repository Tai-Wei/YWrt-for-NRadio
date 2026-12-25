// SPDX-License-Identifier: GPL-3.0-only
'use strict';
'require baseclass';

const SVG = 'http://www.w3.org/2000/svg';

const ICONS = {
	check: 'M5 12.5l4.5 4.5L19 7.5',
	warn: 'M12 4 3 19.5h18zM12 10v4.5M12 17h.01',
	info: 'M12 20a8 8 0 1 0 0-16 8 8 0 0 0 0 16zM12 11.5V16M12 8.5h.01',
	pulse: 'M3 12h3.5L9 5.5l5 13 2.5-6.5H21',
	gear: 'M4 7h10M18 7h2M4 17h2M10 17h10M16 4.5v5M8 14.5v5'
};

function add(node, kid) {
	if (Array.isArray(kid))
		kid.forEach(k => add(node, k));
	else if (kid != null && kid !== false)
		node.append(kid);
}

function h(tag, attrs, ...kids) {
	const node = tag[0] === '~' ? document.createElementNS(SVG, tag.slice(1)) : document.createElement(tag);

	for (const name in (attrs || {})) {
		const value = attrs[name];

		if (value == null || value === false)
			continue;

		if (name === 'on')
			for (const type in value)
				node.addEventListener(type, value[type]);
		else
			node.setAttribute(name, value === true ? '' : value);
	}

	add(node, kids);
	return node;
}

function fill(node, ...kids) {
	node.replaceChildren();
	add(node, kids);
	return node;
}

function txt(node, value) {
	value = String(value);
	if (node.textContent !== value)
		node.textContent = value;
}

function kind(node, value) {
	if (node.dataset.k !== value)
		node.dataset.k = value;
}

let pop = null, open = null;

function hide() {
	if (pop)
		pop.hidden = true;
	if (open)
		open.setAttribute('aria-expanded', 'false');
	open = null;
}

function show(button, name, text) {
	const root = button.closest('.na');

	if (!root)
		return;

	if (!pop || !root.contains(pop))
		root.append(pop = h('div', { class: 'na-pop', id: 'na-pop', role: 'tooltip' }));

	hide();
	open = button;
	button.setAttribute('aria-expanded', 'true');
	fill(pop, h('b', {}, name), text);
	pop.hidden = false;

	const at = button.getBoundingClientRect(), page = root.getBoundingClientRect();
	const right = Math.min(window.innerWidth - 12, page.right) - pop.offsetWidth;
	const below = at.bottom + 8 + pop.offsetHeight <= window.innerHeight;

	pop.style.left = Math.max(12, page.left, Math.min(right, at.left + at.width / 2 - pop.offsetWidth / 2)) + 'px';
	pop.style.top = (below ? at.bottom + 8 : at.top - pop.offsetHeight - 8) + 'px';
}

window.addEventListener('keydown', ev => { if (ev.key === 'Escape') hide(); });
window.addEventListener('scroll', hide, true);

return baseclass.extend({
	h, fill, txt, kind,

	number(value) {
		return Math.round(value).toLocaleString('en-US');
	},

	icon(name) {
		return h('~svg', { viewBox: '0 0 24 24', class: 'na-icon', 'aria-hidden': 'true' }, h('~path', { d: ICONS[name] }));
	},

	term(name, text, label) {
		const button = h('button', {
			type: 'button', class: 'na-i',
			'aria-label': _('About %s').format(name), 'aria-expanded': 'false', 'aria-describedby': 'na-pop',
			on: {
				pointerenter: () => show(button, name, text),
				pointerleave: ev => { if (ev.pointerType === 'mouse') hide(); },
				focus: () => show(button, name, text),
				blur: hide,
				click: ev => { ev.preventDefault(); ev.stopPropagation(); show(button, name, text); }
			}
		}, 'i');

		return h('span', { class: 'na-term' }, label || name, button);
	}
});
