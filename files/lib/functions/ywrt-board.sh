#!/bin/sh

ywrt_board() {
	if [ -n "${YWRT_BOARD_OVERRIDE:-}" ]; then
		echo "$YWRT_BOARD_OVERRIDE"
		return 0
	fi

	if [ -r /tmp/sysinfo/board_name ]; then
		cat /tmp/sysinfo/board_name
		return 0
	fi

	if [ -r /proc/device-tree/compatible ]; then
		tr -d '\000' < /proc/device-tree/compatible 2>/dev/null
		return 0
	fi

	echo unknown
}

ywrt_board_is() {
	local b want

	b=$(ywrt_board)
	for want in "$@"; do
		[ "$b" = "$want" ] && return 0
		case "$b" in
		"$want"*) return 0 ;;
		esac
	done

	return 1
}

ywrt_is_proplus() {
	ywrt_board_is hcmt,wt9174 nradio,c2000pro
}

ywrt_is_ultra() {
	ywrt_board_is nradio,wt9500 hcmt,wt9500
}

ywrt_is_max() {
	ywrt_board_is nradio,wt9303 hcmt,wt9303
}

ywrt_is_c2000() {
	ywrt_is_proplus || ywrt_is_ultra || ywrt_is_max
}
