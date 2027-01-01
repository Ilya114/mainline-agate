#!/bin/bash
# Builds userdata-agate.img: Arch Linux ARM with Phosh for the Xiaomi 11T, with the patched
# libcamera (autofocus), Snapshot (flash), ModemManager (modem) and OpenGPS.  With the modem come
# Calls and Chats (gnome-calls, chatty) of Arch.
# Run build-kernel.sh first.  Without arguments it prints what it can do.
#
# Each folder in builders/packages is a package: its PKGBUILD says which commit to clone,
# the patches come from the folder of the same name in patches/.  It is compiled in an
# Arch Linux ARM system in build/arch/root, and only when something in it has changed.
# The compilers are clang and Rust of this PC, everything else in there runs through QEMU.
# A package that you built on the phone is taken as it is: put the .pkg.tar.xz into
# build/arch/packages before the first run.
#
# No root needed.  Nothing is flashed.
set -euo pipefail

TOP=$(cd "$(dirname "$0")/.." && pwd)
BUILD=$TOP/build
WORK=$BUILD/arch
ROOT=$WORK/root
PKGS=$WORK/packages
CACHE=$WORK/cache
BOOT=${BOOT:-$BUILD/boot-agate.img}
OUT=$BUILD/userdata-agate.img
MKARCH=$BUILD/linux/tools/agate/mkarch.py

die() { echo "ERROR: $*" >&2; exit 1; }

usage() {
	cat <<'EOF'
Builds Arch Linux ARM with Phosh for the Xiaomi 11T: build/userdata-agate.img
Run build-kernel.sh first. No root needed, nothing is flashed.

Usage: bash builders/build-arch.sh COMMAND [OPTIONS]

Commands:
  all                 the whole system
  packages            only build the patched packages
  src                 only clone and patch their sources
  help                this text

Options:
  --with-panvk        also PanVK, the Vulkan driver, experimental
  --no-packages       without the patched packages
  --no-modem          do not set up the modem at the first start, no Calls and Chats
  --no-gps            do not set up the GPS at the first start
  --apn NAME          access point of the mobile network, asked for when not given
  --add PACKAGE       one more package of Arch (can be repeated)
  --ssh-key FILE      public key for ssh over Wi-Fi
  --mirror URL        this mirror and not the fastest one
  --qemu              with the compilers of the ARM system, slow

Examples:
  bash builders/build-arch.sh all
  bash builders/build-arch.sh all --with-panvk --apn internet --add tmux
  bash builders/build-arch.sh packages --with-panvk
EOF
}
[ $# -gt 0 ] || { usage; exit 0; }

what=all packages=1 native=1 modem=1 panvk=0 apn= mirror=() args=()
while [ $# -gt 0 ]; do
	case $1 in
	all | src | packages) what=$1 ;;
	help | -h | --help) usage; exit 0 ;;
	--no-packages) packages=0 ;;
	--qemu) native=0 ;;
	--no-modem) modem=0; args+=("$1") ;;
	--no-gps) args+=("$1") ;;
	--with-panvk) panvk=1 ;;
	--apn) [ $# -ge 2 ] || die "$1 needs a value"; apn=$2; shift ;;
	--mirror) [ $# -ge 2 ] || die "$1 needs a value"; mirror=(--mirror "$2"); shift ;;
	--add | --ssh-key) [ $# -ge 2 ] || die "$1 needs a value"; args+=("$1" "$2"); shift ;;
	*) die "unknown argument: $1, see: bash builders/build-arch.sh help" ;;
	esac
	shift
done
[ $panvk = 0 ] || [ $packages = 1 ] || die "--with-panvk needs the packages, not --no-packages"

need="git"
[ $what = src ] || need="git python3 gpg openssl mke2fs debugfs e2fsck"
miss=()
for t in $need; do PATH=$PATH:/usr/sbin:/sbin command -v "$t" >/dev/null || miss+=("$t"); done
[ ${#miss[@]} -eq 0 ] || die "missing programs: ${miss[*]}"
if [ $what != src ]; then
	python3 -c 'import sys; sys.exit(sys.version_info < (3, 9))' || die "Python 3.9 or newer is needed"
	[ "$(id -u)" != 0 ] || die "please run it as a user, not as root"
	[ -f "$MKARCH" ] || die "no patched sources, run first: bash builders/build-kernel.sh"
	grep -q -- --no-gps "$MKARCH" || die "build/linux is too old, run first: bash builders/build-kernel.sh"
fi
[ $what != all ] || [ -f "$BOOT" ] || die "no $BOOT, run first: bash builders/build-kernel.sh"
mkdir -p "$PKGS" "$CACHE" "$WORK/src"
if [ $what != src ]; then
	free=$(df --output=avail -B1G "$BUILD" | tail -1)
	[ "$free" -ge 12 ] || die "$free GiB of free space, 12 or more are needed"
fi

# ----------------------------------------------------- patched packages

shopt -s nullglob

# var PACKAGE NAME: a variable of its PKGBUILD, one element per line
var() { (set +u; . "$TOP/builders/packages/$1/PKGBUILD"; declare -n v=$2; printf '%s\n' "${v[@]}"); }

# what the package is made of
stamp() { cat "$TOP/builders/packages/$1"/* "$TOP/patches/$1"/*.patch | sha256sum | cut -d' ' -f1; }

# finished PACKAGE: its file, nothing if there is none
finished() {
	local f found=()
	for f in "$PKGS/$(var "$1" pkgname)"-[0-9]*.pkg.tar.*; do
		case $f in *.sig | *.part) ;; *) found+=("$f") ;; esac
	done
	[ ${#found[@]} -le 1 ] || die "more than one package in $PKGS, keep only one: ${found[*]##*/}"
	[ ${#found[@]} -eq 0 ] || echo "${found[0]}"
}

# Clone and patch.  Changes made in the folder by hand are lost when the patches change.
prepare() {
	local p=$1 dir=$WORK/src/$1 url tag commit patches
	url=$(var "$p" _url) tag=$(var "$p" _tag) commit=$(var "$p" _commit)
	patches=("$TOP/patches/$p"/*.patch)
	[ ${#patches[@]} -gt 0 ] || die "no patches in patches/$p"
	if [ -d "$dir" ] && [ "$(cat "$dir.stamp" 2>/dev/null)" = "$(stamp "$p")" ]; then
		echo "== $p: sources are ready"
		return
	fi
	: >"$dir.stamp"
	[ -d "$dir/.git" ] || git init -q "$dir"
	if ! git -C "$dir" cat-file -e "$commit^{commit}" 2>/dev/null; then
		echo "== $p: cloning $url, ${tag:-$commit}"
		git -C "$dir" fetch -q --depth 1 "$url" "${tag:+refs/tags/}${tag:-$commit}"
		[ "$(git -C "$dir" rev-parse 'FETCH_HEAD^{commit}')" = "$commit" ] ||
			die "$p: $tag is another commit than $commit"
	fi
	[ ! -d "$dir/.git/rebase-apply" ] || git -C "$dir" am --abort
	git -C "$dir" -c advice.detachedHead=false checkout -qf "$commit"
	git -C "$dir" clean -qfdx
	echo "== $p: applying ${#patches[@]} patches"
	git -C "$dir" -c user.name=agate -c user.email=agate@localhost -c commit.gpgsign=false \
		am -q "${patches[@]}" || die "$p: a patch does not apply, see above"
	stamp "$p" >"$dir.stamp"
}

# inside COMMAND...: run it in the ARM system
binds=()
inside() {
	bwrap --unshare-all --share-net --die-with-parent --uid 1000 --gid 1000 \
		--bind "$ROOT" / --proc /proc --dev /dev --bind "$WORK/work" /work \
		--ro-bind /etc/resolv.conf /etc/resolv.conf "${binds[@]}" --chdir /work \
		--clearenv --setenv PATH /cross/bin:/usr/bin --setenv HOME /work/home --setenv USER builder \
		--setenv LANG C.UTF-8 --setenv TERM "${TERM:-dumb}" -- "$@"
}

check_emulation() {
	command -v bwrap >/dev/null || die "bwrap is missing
Arch:          sudo pacman -S bubblewrap
Fedora:        sudo dnf install bubblewrap
Debian/Ubuntu: sudo apt install bubblewrap"
	[ "$(uname -m)" != aarch64 ] || return 0
	# F: the kernel keeps QEMU open, so that it need not be inside the ARM system
	local f
	for f in /proc/sys/fs/binfmt_misc/*aarch64*; do
		if grep -qx enabled "$f" && grep -q '^flags:.*F' "$f"; then return 0; fi
	done
	die "this PC does not start ARM programs yet, QEMU is missing
Arch:          sudo pacman -S qemu-user-static qemu-user-static-binfmt
Fedora:        sudo dnf install qemu-user-static-aarch64
Debian/Ubuntu: sudo apt install qemu-user-static binfmt-support
Afterwards:    sudo systemctl restart systemd-binfmt
Or build the packages on the phone, or leave them out with --no-packages."
}

# ------------------------------------------- the compilers of this PC
#
# They run inside the ARM system without QEMU.  /usr of this PC is at /native/usr there,
# /cross/bin has cc, c++, cargo and others that start them with the right arguments.
# Headers and libraries are those of the ARM system.

ARM=aarch64-unknown-linux-gnu
rust=0 rust_home= rust_bin= host= libs=

HINT="Arch:          sudo pacman -S --needed base-devel clang lld rust rust-aarch64-gnu
Fedora:        sudo dnf install gcc clang lld rust cargo rust-std-static-aarch64-unknown-linux-gnu
Debian/Ubuntu: sudo apt install build-essential clang lld rustup
               rustup default stable; rustup target add $ARM
With rustup:   rustup target add $ARM
Or compile everything through QEMU, which takes hours: --qemu"

# find_compilers PACKAGE...
find_compilers() {
	local p t d
	[ $native = 1 ] || return 0
	if [ "$(uname -m)" != x86_64 ]; then native=0; return 0; fi
	for p in "$@"; do
		if var "$p" makedepends | grep -x rust >/dev/null; then rust=1; fi
	done
	for t in clang clang++ ld.lld; do
		[ -x "/usr/bin/$t" ] || die "/usr/bin/$t is missing
$HINT"
	done
	t=("$(readlink -f /usr/bin/clang)" "$(readlink -f /usr/bin/ld.lld)")
	if [ $rust = 1 ]; then
		command -v rustc >/dev/null && command -v cargo >/dev/null || die "Rust is missing
$HINT"
		# with rustup the real programs are in the home folder
		rust_home=$(rustc --print sysroot)
		host=$(rustc -vV | sed -n 's/^host: //p')
		d=$(rustc -V | cut -d' ' -f2)
		[ "$(printf '%s\n' 1.92 "$d" | sort -V | head -1)" = 1.92 ] || die "Rust $d is too old, Snapshot needs 1.92.  With rustup: rustup update
$HINT"
		[ -d "$rust_home/lib/rustlib/$ARM/lib" ] || die "Rust of this PC cannot compile for $ARM
$HINT"
		if [ "$rust_home" = /usr ]; then rust_bin=/native/usr/bin; else rust_bin=/native/rust/bin; fi
		t+=("$rust_home/bin/rustc" "$rust_home/bin/cargo")
	fi
	# where their libraries are
	while read -r d; do
		# Rust of rustup finds its own
		case $d in /usr/*) ;; *) continue ;; esac
		libs+=${libs:+:}/native$d
	done < <(ldd "${t[@]}" | sed -n 's/.*=> \(\/[^ ]*\) .*/\1/p' | while read -r d; do
		dirname "$(readlink -f "$d")"
	done | sort -u)
	[[ $libs == */usr/* ]] || die "could not find the libraries of clang on this PC, try --qemu"
}

script() { cat >"$ROOT/cross/bin/$1"; chmod 755 "$ROOT/cross/bin/$1"; }

setup_compilers() {
	local gcc t d
	[ $native = 1 ] || return 0
	mkdir -p "$ROOT"/cross/bin "$ROOT"/native/usr
	# clang must not take the folders of this PC for those of the ARM system
	ln -s . "$ROOT/arm"
	[ -e "$ROOT/lib64" ] || ln -s usr/lib "$ROOT/lib64"
	for d in lib lib64; do
		[ ! -L "/$d" ] || ln -s "$(readlink "/$d" | sed 's,^/,,')" "$ROOT/native/$d"
	done
	binds=(--ro-bind /usr /native/usr
		--ro-bind "$(readlink -f /lib64/ld-linux-x86-64.so.2)" /lib64/ld-linux-x86-64.so.2)
	[ $rust = 0 ] || [ "$rust_home" = /usr ] || binds+=(--ro-bind "$rust_home" /native/rust)

	gcc=("$ROOT"/usr/lib/gcc/$ARM/*/crtbegin.o)
	[ ${#gcc[@]} -eq 1 ] || die "no GCC in the ARM system"
	gcc=${gcc[0]%/crtbegin.o}
	gcc=/arm${gcc#"$ROOT"}
	for t in clang clang++; do
		# link-time optimisation would need the ar of LLVM as well
		script $t <<-EOF
			#!/bin/bash
			a=()
			for x; do case \$x in -flto* | -ffat-lto-objects | -fno-fat-lto-objects) ;; *) a+=("\$x") ;; esac; done
			export LD_LIBRARY_PATH=$libs
			exec /native/usr/bin/$t --no-default-config --target=$ARM --sysroot=/arm \\
				--start-no-unused-arguments --gcc-install-dir=$gcc --ld-path=/native/usr/bin/ld.lld \\
				--end-no-unused-arguments "\${a[@]}"
		EOF
	done
	for t in cc gcc; do ln -s clang "$ROOT/cross/bin/$t"; done
	for t in c++ g++; do ln -s clang++ "$ROOT/cross/bin/$t"; done
	[ $rust = 1 ] || return 0

	# programs that run while something is compiled: for this PC
	script hostcc <<-EOF
		#!/bin/bash
		a=()
		for x; do case \$x in -march=* | -mbranch-protection=* | -flto*) ;; *) a+=("\$x") ;; esac; done
		export LD_LIBRARY_PATH=$libs
		exec /native/usr/bin/clang --no-default-config --target=$host --sysroot=/native \\
			--start-no-unused-arguments --ld-path=/native/usr/bin/ld.lld -Wl,-rpath,$libs \\
			--end-no-unused-arguments "\${a[@]}"
	EOF
	script cargo <<-EOF
		#!/bin/bash
		# With another target cargo puts the programs one folder deeper than the packages
		# expect them, so they are copied.
		set -e
		export LD_LIBRARY_PATH=$libs PATH=/cross/bin:/usr/bin
		export RUSTC=$rust_bin/rustc RUSTDOC=$rust_bin/rustdoc
		export CARGO_BUILD_TARGET=$ARM PKG_CONFIG_ALLOW_CROSS=1
		export CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER=/cross/bin/cc
		export CARGO_TARGET_X86_64_UNKNOWN_LINUX_GNU_LINKER=/cross/bin/hostcc
		export CC_aarch64_unknown_linux_gnu=/cross/bin/cc AR_aarch64_unknown_linux_gnu=/usr/bin/ar
		export CC_x86_64_unknown_linux_gnu=/cross/bin/hostcc AR_x86_64_unknown_linux_gnu=/usr/bin/ar
		$rust_bin/cargo "\$@"
		[ "\$1" = build ] || exit 0
		top=\$PWD
		while [ \$# -gt 0 ]; do
			case \$1 in
			--manifest-path) top=\$(dirname "\$2") ;;
			--manifest-path=*) top=\$(dirname "\${1#*=}") ;;
			esac
			shift
		done
		top=\${CARGO_TARGET_DIR:-\$top/target}
		for d in release debug; do
			for f in "\$top/$ARM/\$d"/*; do
				[ -f "\$f" ] && [ -x "\$f" ] || continue
				mkdir -p "\$top/\$d"
				cp -p "\$f" "\$top/\$d/"
			done
		done
	EOF
}

# a small program in each language, before an hour is spent on the real ones
try_compilers() {
	local t=$WORK/work/try
	[ $native = 1 ] || return 0
	mkdir -p "$t/src"
	cat >"$t/a.cpp" <<-'EOF'
		#include <algorithm>
		#include <chrono>
		#include <functional>
		#include <iostream>
		#include <map>
		#include <memory>
		#include <optional>
		#include <string>
		#include <thread>
		#include <variant>
		#include <vector>
		int main() {
			std::vector<std::string> v{"C++"};
			try { v.at(1); } catch (const std::exception &) { std::cout << v[0] << " works\n"; }
		}
	EOF
	cat >"$t/Cargo.toml" <<-'EOF'
		[package]
		name = "try"
		version = "0.1.0"
		edition = "2021"
	EOF
	cat >"$t/build.rs" <<-'EOF'
		// pkg-config is a program of the ARM system, this one is not
		fn main() {
			let s = std::process::Command::new("pkg-config").arg("--version").status().unwrap();
			assert!(s.success());
			println!("cargo:rustc-env=BUILT=yes");
		}
	EOF
	echo 'fn main() { println!("Rust works, {} {}", std::env::consts::ARCH, env!("BUILT")); }' >"$t/src/main.rs"
	echo "== Trying the compilers of this PC"
	inside /usr/bin/bash -ec 'cd try; c++ -std=c++20 -O2 -o a a.cpp; ./a' ||
		die "clang of this PC does not work with the ARM system, see above. Without it: --qemu"
	[ $rust = 1 ] || return 0
	inside /usr/bin/bash -ec 'cd try; cargo build -q --release --offline; target/release/try' ||
		die "Rust of this PC does not work with the ARM system, see above. Without it: --qemu"
}

drop_root() {
	local d
	for d in "${WORK:?}/root" "${WORK:?}/work"; do
		[ -d "$d" ] || continue
		# some folders in there are read-only, those of the certificates for example
		find "$d" -type d ! -perm -u=rwx -exec chmod u+rwx {} \;
		rm -rf "${d:?}"
	done
}

make_root() {
	local p d add=()
	drop_root
	mkdir -p "$WORK/work/home"
	for d in base-devel ca-certificates $(for p in "$@"; do var "$p" depends; var "$p" makedepends; done | sort -u); do
		add+=(--add "$d")
	done
	python3 "$MKARCH" --unpack "$ROOT" --cache "$CACHE" "${mirror[@]}" "${add[@]}"
	mkdir -p "$ROOT"/{work,proc,dev,tmp}
	[ -e "$ROOT/etc/resolv.conf" ] || : >"$ROOT/etc/resolv.conf"
	inside /usr/bin/true || die "the ARM system does not start, see above"
	# what pacman would have done: the certificates are for the downloads of cargo
	inside /usr/bin/bash -c 'ldconfig 2>/dev/null; update-ca-trust' || die "could not set up the ARM system"
	setup_compilers
	try_compilers
}

build_package() {
	local p=$1 dir=$WORK/work/$1 made
	echo "== $p: compiling, this takes a while"
	cp -r "$TOP/builders/packages/$p" "$dir"
	cp -r "$WORK/src/$p" "$dir/source"
	# --nodeps: everything is there, but not through pacman
	inside /usr/bin/env PKGEXT=.pkg.tar.gz PKGDEST=/work/done PACKAGER=mainline-agate \
		/usr/bin/bash -c 'mkdir -p /work/done && cd "$1" && makepkg --nodeps --noconfirm' - "/work/$p" 2>&1 |
		tee "$WORK/$p.log" || die "$p was not built, see $WORK/$p.log"
	made=("$WORK/work/done/$(var "$p" pkgname)"-[0-9]*.pkg.tar.gz)
	[ ${#made[@]} -eq 1 ] || die "$p: no package came out, see $WORK/$p.log"
	mv "${made[0]}" "$PKGS/"
	stamp "$p" >"$PKGS/$p.stamp"
}

if [ $packages = 1 ]; then
	todo=() all=()
	for d in "$TOP"/builders/packages/*/PKGBUILD; do
		p=$(basename "$(dirname "$d")")
		[ "$p" != panvk ] || [ $panvk = 1 ] || continue
		all+=("$p")
		if [ $what = src ]; then
			prepare "$p"
			continue
		fi
		have=$(finished "$p")
		if [ -n "$have" ] && [ ! -f "$PKGS/$p.stamp" ]; then
			echo "== $p: taking ${have##*/} as it is"
		elif [ -n "$have" ] && [ "$(cat "$PKGS/$p.stamp")" = "$(stamp "$p")" ]; then
			echo "== $p: ${have##*/} is up to date"
		else
			# of an earlier version, built by this script
			[ -z "$have" ] || rm -f "${have:?}"
			todo+=("$p")
		fi
	done
	[ $what != src ] || { echo "== Sources: $WORK/src"; exit 0; }
	if [ ${#todo[@]} -gt 0 ]; then
		check_emulation
		find_compilers "${todo[@]}"
		for p in "${todo[@]}"; do prepare "$p"; done
		make_root "${todo[@]}"
		for p in "${todo[@]}"; do build_package "$p"; done
		drop_root
	fi
	for p in "${all[@]}"; do args+=(--local "$(finished "$p")"); done
	# the camera for PipeWire, and "cam"
	args+=(--add pipewire-libcamera --add libcamera-tools)
	# vulkaninfo and vkcube
	[ $panvk = 0 ] || args+=(--add vulkan-tools)
fi
[ $what = all ] || { echo "== Packages: $PKGS"; exit 0; }

# -------------------------------------------------------------- system

read -rp "Name of the user on the phone [$(id -un)]: " user
user=${user:-$(id -un)}
echo "The PIN unlocks the screen and is the password for sudo. Best only digits, 6 or more."
while :; do
	read -rsp "PIN: " pin; echo
	read -rsp "Again: " again; echo
	[ "$pin" = "$again" ] || { echo "Not the same"; continue; }
	[ ${#pin} -ge 4 ] || { echo "Too short"; continue; }
	break
done
hash=$(printf '%s\n' "$pin" | openssl passwd -6 -stdin)
unset pin again
if [ $packages = 1 ] && [ $modem = 1 ] && [ -z "$apn" ]; then
	read -rp "Access point (APN) of the mobile network [internet]: " apn
fi
[ -z "$apn" ] || args+=(--apn "$apn")
# telephone and messages, of no use without our ModemManager
if [ $packages = 1 ] && [ $modem = 1 ]; then
	args+=(--add gnome-calls --add chatty)
fi

lang=${LANG:-en_US.UTF-8}
case $lang in *.UTF-8 | *.utf8) lang=${lang%.*}.UTF-8 ;; *) lang=en_US.UTF-8 ;; esac
[ "$lang" != C.UTF-8 ] || lang=en_US.UTF-8
zone=$(readlink -f /etc/localtime); zone=${zone#*/zoneinfo/}
case $zone in /* | "") zone=UTC ;; esac

python3 "$MKARCH" "$BOOT" "$OUT" --cache "$CACHE" --user "$user" --password-hash "$hash" \
	--lang "$lang" --timezone "$zone" "${mirror[@]}" "${args[@]}"
cat <<EOF

To flash it. WARNING: the second command erases all data on the phone for good.
  fastboot flash boot_a "$BOOT"
  fastboot flash userdata "$OUT"
  fastboot reboot
EOF
