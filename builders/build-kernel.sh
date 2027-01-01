#!/bin/bash
# Builds the kernel and boot-agate.img for the Xiaomi 11T (agate).
#
#   bash builders/build-kernel.sh          patch, build, make build/boot-agate.img
#   bash builders/build-kernel.sh src      only prepare the patched sources
#
# The sources are linux/ of this repository, as committed, plus patches/linux/*.patch.
# They are put together in build/linux; linux/ itself is never changed.  The next run
# only applies what is new and only compiles what has changed.
#
# builders/boot-template.img is the boot image of Xiaomi without kernel and ramdisk: what is left
# are the load addresses and the device tree that the bootloader wants to see.  Xiaomi
# has published the sources of that tree with its kernel (GPL-2.0).
#
# STOCK=FILE   another template, for example a whole stock boot image
# ROOTFS=FILE  Alpine mini root file system, downloaded when not given
# JOBS=N       how many jobs at the same time
# Nothing is flashed.
set -euo pipefail

TOP=$(cd "$(dirname "$0")/.." && pwd)
BUILD=$TOP/build
SRC=$BUILD/linux
OUT=$BUILD/kernel
LOG=$BUILD/kernel.log
BOOT=$BUILD/boot-agate.img
STOCK=${STOCK:-$TOP/builders/boot-template.img}
ALPINE=alpine-minirootfs-3.25.1-aarch64.tar.gz
ALPINE_URL=https://dl-cdn.alpinelinux.org/alpine/v3.25/releases/aarch64/$ALPINE
ALPINE_SHA=ec3045bc27d4fdb0a6f4405f7f8a71058477832225c03f853f062e949d442964
# the tree the patches were made for: MT6891-Mainline/linux, commit 48783d25aae2
BASE_TREE=e1adce806c16eb5bef728f872f7fa0d391be0bf0

die() { echo "ERROR: $*" >&2; exit 1; }

case ${1:-} in '' | src) ;; *) die "unknown argument: $1" ;; esac

need="git tar sha256sum"
[ "${1:-}" = src ] || need="$need make clang ld.lld llvm-objcopy flex bison bc python3 openssl curl"
miss=()
for t in $need; do command -v "$t" >/dev/null || miss+=("$t"); done
if [ ${#miss[@]} -gt 0 ]; then
	echo "Missing programs: ${miss[*]}"
	echo "Arch:          sudo pacman -S --needed git base-devel clang lld llvm bc python openssl libelf curl"
	echo "Fedora:        sudo dnf install git make clang lld llvm flex bison bc python3 openssl openssl-devel elfutils-libelf-devel curl"
	echo "Debian/Ubuntu: sudo apt install git make clang lld llvm flex bison bc python3 openssl libssl-dev libelf-dev curl"
	exit 1
fi

# ------------------------------------------------------------- sources

base=$(git -C "$TOP" rev-parse --verify -q HEAD:linux) || die "linux/ is not in the last commit of $TOP"
[ "$base" = "$BASE_TREE" ] || echo "Note: linux/ is not the tree the patches were made for, they may not apply."
git -C "$TOP" diff --quiet HEAD -- linux || echo "Note: changes in linux/ that are not committed are left out."

mkdir -p "$BUILD"
if [ "$(cat "$BUILD/linux.base" 2>/dev/null)" != "$base" ]; then
	echo "== Copying linux/ to build/linux"
	[ ! -e "$SRC" ] || die "build/linux was made from another linux/, or its copying was interrupted.
Save your own work from it, delete the folder $SRC and run this again"
	mkdir "$SRC"
	git -C "$TOP" archive "$base" | tar -x -C "$SRC"
	git -C "$SRC" init -q
	git -C "$SRC" symbolic-ref HEAD refs/heads/agate
	git -C "$SRC" config user.name agate
	git -C "$SRC" config user.email agate@localhost
	git -C "$SRC" config gc.auto 0
	git -C "$SRC" config commit.gpgsign false
	git -C "$SRC" config core.autocrlf false
	git -C "$SRC" add -Af
	git -C "$SRC" commit -qm "linux/ of mainline-agate, tree $base"
	git -C "$SRC" tag base
	: >"$BUILD/linux.applied"
	echo "$base" >"$BUILD/linux.base"
fi

cd "$SRC"
[ ! -d .git/rebase-apply ] || git am --abort
# commits and changes of your own are not thrown away
[ -z "$(git status --porcelain --untracked-files=no)" ] ||
	die "build/linux has changes. Make a patch of them, or drop them: git -C build/linux reset --hard"
mapfile -t have <"$BUILD/linux.applied"
[ "$(git rev-list --count base..HEAD)" = ${#have[@]} ] ||
	die "build/linux has commits of its own. Save them as patches in patches/linux, then delete build/linux"

shopt -s nullglob
patches=("$TOP"/patches/linux/*.patch)
[ ${#patches[@]} -gt 0 ] || die "no patches in patches/linux"
mapfile -t want < <(sha256sum "${patches[@]}" | cut -d' ' -f1)
old=
n=0
while [ $n -lt ${#have[@]} ] && [ $n -lt ${#want[@]} ] && [ "${have[n]}" = "${want[n]}" ]; do n=$((n + 1)); done
if [ $n -lt ${#have[@]} ]; then
	echo "== Patches have changed from number $((n + 1)) on"
	old=$(git rev-parse HEAD)
	# to give files that end up the same their old time again: make goes by it
	git log -z --format= --name-only "HEAD~$((${#have[@]} - n))..HEAD" | sort -zu |
		xargs -0r stat -c '%.9Y %n' >"$BUILD/linux.times" 2>/dev/null || true
	git reset -q --hard "HEAD~$((${#have[@]} - n))"
	printf '%s\n' "${have[@]:0:n}" | sed '/^$/d' >"$BUILD/linux.applied"
fi
if [ $n -lt ${#want[@]} ]; then
	echo "== Applying $((${#want[@]} - n)) of ${#want[@]} patches"
	if ! git am -q "${patches[@]:n}"; then
		bad=$(cat .git/rebase-apply/next)
		git am --abort
		die "this patch does not apply: ${patches[n + bad - 1]}"
	fi
	printf '%s\n' "${want[@]}" >"$BUILD/linux.applied"
fi
if [ -n "$old" ]; then
	git diff --name-only "$old" >"$BUILD/linux.changed"
	while read -r time name; do
		[ ! -f "$name" ] || grep -qxF -- "$name" "$BUILD/linux.changed" || touch -d "@$time" -- "$name"
	done <"$BUILD/linux.times"
fi
echo "== Sources: $SRC, ${#want[@]} patches"
[ "${1:-}" != src ] || exit 0

# --------------------------------------------------------------- build

if [ -z "${ROOTFS:-}" ]; then
	ROOTFS=$BUILD/$ALPINE
	if ! echo "$ALPINE_SHA  $ROOTFS" | sha256sum -c --status 2>/dev/null; then
		echo "== Downloading $ALPINE"
		curl -fL --retry 3 -o "$ROOTFS.part" "$ALPINE_URL"
		echo "$ALPINE_SHA  $ROOTFS.part" | sha256sum -c --status || die "wrong checksum of $ALPINE"
		mv "$ROOTFS.part" "$ROOTFS"
	fi
fi
[ -f "$ROOTFS" ] || die "no file $ROOTFS"

mkdir -p "$OUT"
M=(make "O=$OUT" ARCH=arm64 LLVM=1 "-j${JOBS:-$(nproc)}")
{
	"${M[@]}" agate_defconfig
	"${M[@]}" Image headers
	# init and the keyboard on the screen: one static file each, without a C library
	for prog in init fbkeyboard; do
		clang --target=aarch64-linux-gnu -fuse-ld=lld -nostdlib -static -Os -Wall -ffreestanding \
			-fno-stack-protector -fno-asynchronous-unwind-tables \
			-nostdinc -isystem "$(clang -print-resource-dir)/include" \
			-Itools/include/nolibc -I"$OUT/usr/include" -o "$BUILD/$prog" "tools/agate/$prog.c"
	done
	# the program of FPC for the fingerprints has 32 bits, and so has the one that runs it
	make "O=$BUILD/arm" ARCH=arm LLVM=1 headers
	clang --target=arm-linux-gnueabi -march=armv8-a -marm -mfpu=neon -mfloat-abi=softfp -fuse-ld=lld \
		-nostdlib -static -O2 -Wall -ffreestanding -fno-builtin -fno-stack-protector -fno-unwind-tables \
		-fno-asynchronous-unwind-tables -nostdinc -isystem "$(clang -print-resource-dir)/include" \
		-Itools/include/nolibc -I"$BUILD/arm/usr/include" -Wl,--image-base=0x10000000 \
		-o "$BUILD/agate-fpd" tools/agate/arch/agate-fpd.c
	# loaded into Phosh, see the comment in the file
	clang --target=aarch64-linux-gnu -fuse-ld=lld -nostdlib -shared -fPIC -Os -Wall -ffreestanding \
		-fno-stack-protector -Wl,-soname,agate-phosh-touch.so -Wl,-z,lazy -Wl,-z,max-page-size=65536 \
		-o "$BUILD/agate-phosh-touch.so" tools/agate/arch/phosh-touch.c
	python3 tools/agate/mkboot.py --selftest "$STOCK"
	python3 tools/agate/mkboot.py "$STOCK" "$OUT/arch/arm64/boot/Image" "$BUILD/init" "$BOOT.part" \
		--rootfs "$ROOTFS" --keyboard "$BUILD/fbkeyboard" --phosh-touch "$BUILD/agate-phosh-touch.so" \
		--fingerprint "$BUILD/agate-fpd"
	mv "$BOOT.part" "$BOOT"
} </dev/null 2>&1 | tee "$LOG"

cat <<EOF

== Done: $BOOT
Flash it with: fastboot flash boot_a build/boot-agate.img
EOF
