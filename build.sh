#!/bin/bash
set -euo pipefail

cd "$(dirname "$0")"

JOBS="${JOBS:-$(nproc)}"
MODEL="${1:-${MODEL:-}}"
DEFCONFIG=""

case "$MODEL" in
"") ;;
proplus|c2000proplus) DEFCONFIG=defconfig/c2000proplus.config ;;
ultra|c2000ultra|c2000-ultra) DEFCONFIG=defconfig/c2000-ultra.config ;;
max|c2000max|c2000-max) DEFCONFIG=defconfig/c2000-max.config ;;
*)
	echo "!! unknown model '$MODEL' (available: proplus, ultra, max)" >&2
	exit 1
	;;
esac

if [ -n "$DEFCONFIG" ]; then
	cp "$DEFCONFIG" .config
	echo "notice: .config reset from $DEFCONFIG"
fi

[ -f .config ] || {
	echo "!! .config not found. Start from a preset, e.g.:" >&2
	echo "     ./build.sh proplus" >&2
	echo "     ./build.sh ultra" >&2
	echo "     ./build.sh max" >&2
	exit 1
}

if [ ! -s private-key.pem ] || [ ! -s public-key.pem ]; then
	command -v openssl >/dev/null 2>&1 || {
		echo "!! openssl not found, cannot create the apk signing keys" >&2; exit 1; }
	openssl ecparam -name prime256v1 -genkey -noout -out private-key.pem
	openssl ec -in private-key.pem -pubout -out public-key.pem 2>/dev/null
	echo "created apk signing keys"
fi

REV="$(./scripts/getver.sh)"
case "${REV##*-}" in
[0-9]*) ;;
*)
	echo "!! scripts/getver.sh returned '$REV'." >&2
	echo "   base-files would be packaged as version '<release>~${REV##*-}'," >&2
	echo "   which apk rejects, so the image cannot be built." >&2
	echo "   Fix: keep the .git directory, or ship a 'version' file at the top" >&2
	echo "   of the tree containing a string like r0-69fe2f9." >&2
	exit 1
	;;
esac

cfg() { sed -n "s/^$1=\"\{0,1\}\([^\"]*\)\"\{0,1\}$/\1/p" .config 2>/dev/null | head -1; }

[ -d package/feeds ] || echo "!! package/feeds is missing - run ./scripts/feeds update -a && ./scripts/feeds install -a" >&2

OLD_PATH="$PATH"
PATH="$(printf '%s' "$PATH" | tr ':' '\n' | grep -v '[[:space:]]' | paste -sd: -)"
export PATH
if [ "$PATH" != "$OLD_PATH" ]; then
	echo "notice: dropped PATH entries containing whitespace (find -execdir rejects them)"
fi

if [ -s feeds.conf ]; then
	echo "--- feed pins (feeds.conf) ---"
	sed -n "s#^src-git \([^ ]*\) .*\^\([0-9a-f]\{12\}\).*#  \1 @ \2#p" feeds.conf
	echo
fi

if [ "${FROM_DEFCONFIG:-0}" = "1" ] && [ -z "$DEFCONFIG" ]; then
	DEFCONFIG="defconfig/c2000-ultra.config"
	cp "$DEFCONFIG" .config
	echo "notice: .config reset from $DEFCONFIG"
fi

make defconfig

REF=0
if [ -n "$DEFCONFIG" ]; then
	REF=$(grep -c "=y$" "$DEFCONFIG" 2>/dev/null || echo 0)
fi
CUR=$(grep -c "=y$" .config)
if [ "$REF" -gt 0 ] && [ "$CUR" -lt $((REF - 20)) ]; then
	echo "!! .config has only $CUR =y symbols, $DEFCONFIG has $REF." >&2
	echo "   A truncated .config makes make defconfig report No change," >&2
	echo "   so this check is the only thing that catches it." >&2
	echo "   Fix: ./build.sh $MODEL" >&2
	exit 1
fi

BOARD=$(cfg CONFIG_TARGET_BOARD)
SUBTARGET=$(cfg CONFIG_TARGET_SUBTARGET)
DEVICES=$(sed -n -E 's/^CONFIG_TARGET_[a-z0-9]+_[a-z0-9]+_DEVICE_(.*)=y$/\1/p; s/^CONFIG_TARGET_DEVICE_[^=]*_DEVICE_(.*)=y$/\1/p' .config | sort -u | tr '\n' ' ')
[ -n "$BOARD" ] && [ -n "$SUBTARGET" ] || { echo "!! .config has no target" >&2; exit 1; }
OUTDIR="bin/targets/$BOARD/$SUBTARGET"
KCFG=defconfig/config-6.12.proplus
case " $DEVICES " in *" mediatek_nradio_c2000_ultra "*|*" mediatek_nradio_c2000_max "*) KCFG=defconfig/config-6.12.ultra ;; esac
if [ -f "$KCFG" ] && ! cmp -s "$KCFG" target/linux/mediatek/filogic/config-6.12; then
	cp -f "$KCFG" target/linux/mediatek/filogic/config-6.12
	rm -rf build_dir/target-*/linux-mediatek_filogic
fi

echo
echo "  board     : $BOARD"
echo "  subtarget : $SUBTARGET"
echo "  devices   : ${DEVICES:-<none>}"
echo "  revision  : $REV"
echo "  jobs      : $JOBS"

ULTRA_OVERLAY=
cleanup_ultra_overlay() {
	[ -n "$ULTRA_OVERLAY" ] || return 0
	while IFS= read -r f; do
		rm -f "files/$f"
	done < "$ULTRA_OVERLAY"
	rm -f "$ULTRA_OVERLAY"
	ULTRA_OVERLAY=
}
trap cleanup_ultra_overlay EXIT
case " $DEVICES " in
*" mediatek_nradio_c2000_ultra "*)
	if [ -d files-ultra ]; then
		ULTRA_OVERLAY=$(mktemp)
		(cd files-ultra && find . -type f | sed 's#^\./##') > "$ULTRA_OVERLAY"
		mkdir -p files
		cp -a files-ultra/. files/
	fi
	;;
esac

echo
echo "############ build, first pass $(date '+%F %T') ############"
if ! make -j"$JOBS"; then
	echo
	echo "############ first pass failed, re-running with V=s to expose the real error ############"
	make -j"$JOBS" V=s 2>&1 | tail -n 400 || true
	echo "############ end of verbose re-run ############"
	exit 1
fi

echo
echo "############ build, second pass $(date '+%F %T') ############"
R=$(ls -d staging_dir/target-*/root-mediatek 2>/dev/null | head -1)
rm -f staging_dir/target-*/stamp/.target_install
rm -f staging_dir/target-*/stamp/.package_install
rm -f build_dir/target-*/linux-mediatek_filogic/root.squashfs*
mkdir -p "$OUTDIR"
rm -f "$OUTDIR"/*.tar "$OUTDIR"/*.bin "$OUTDIR"/*.itb
[ -n "$R" ] && cp -a files/. "$R/" 2>/dev/null || true
make -j"$JOBS"

echo
echo "############ result $(date '+%F %T') ############"
IMGS=$(ls "$OUTDIR"/*.tar "$OUTDIR"/*.itb 2>/dev/null || true)
[ -n "$IMGS" ] || { echo "!! no image produced in $OUTDIR" >&2; exit 1; }
ls -l $IMGS
md5sum $IMGS
