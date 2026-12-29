# SPDX-License-Identifier: MIT
#
# tools/pins.sh: every outside source of Frog2000, at one exact version.
# Sourced (POSIX sh) by tools/fetch.sh and tools/source-bundle.sh.
# cores/*/build.sh, cores/common.sh and tools/artpack/artpack.py name the
# same commits; tools/fetch.sh --check compares them.
#
# git sources: DIRECTORY URL COMMIT, relative to $IN (build/in)
PINS='
frog2k-linux                 https://github.com/axgdev/frog2k-linux.git              f064b201b6d1d934b1027e494a1386f563f7ed2a
frog2k-linux-frontend        https://github.com/axgdev/frog2k-linux-frontend.git     c72542aa0efa81269c63e997151fadca211712fe
deps/libretro-common         https://github.com/libretro/libretro-common.git         9e2af2c23ff2595f096e2f591ea49a9bcb65401d
deps/gambatte                https://github.com/libretro/gambatte-libretro.git       9b3b5e3cc18ec92f460d37dd551eaf90c55bfcea
deps/quicknes                https://github.com/libretro/QuickNES_Core.git           7848e1ac22b1c69d056ae4cb57710651ff1dd169
deps/snes9x2005              https://github.com/libretro/snes9x2005.git              b60356971fc9caae02cd0853676dced886a08be7
deps/picodrive               https://github.com/libretro/picodrive.git               f0d4a0118a9733a1f10bce5a4ac772c474f9300d
deps/gpsp_multicore          https://github.com/tzubertowski/gpsp_multicore.git      63dd94953c27bb2664872331bbc7f212a088db4b
deps/pce_fast                https://github.com/libretro/beetle-pce-fast-libretro.git 2e08e70fdb558ad865b738d48ffab5b03c4716e7
'
# a second state of libretro-common: the headers PicoDrive and gpSP are built with
LRC_CORES_REV=e2e3eccfd245a04771e6a435320b42234c8cc4d7

# the emulator of the console, for the tests (fetch.sh --qemu)
PINS_QEMU='
frog2k-qemu                  https://github.com/axgdev/frog2k-qemu.git               495ba5a0dcf0bcfbb8217850dde677219bb88d42
'
QEMU_VERSION=10.2.2
QEMU_URL=https://download.qemu.org/qemu-$QEMU_VERSION.tar.xz
QEMU_SHA256=784b296ff29c1417aa72323abcb2d2ea9ab9771724f577dcd785c3b04f21e176

# free test programs (fetch.sh --tests), relative to build/ext
PINS_TESTS='
nes-test-roms                https://github.com/christopherpow/nes-test-roms.git     95d8f621ae55cee0d09b91519a8989ae0e64753b
gba-tests                    https://github.com/jsmolka/gba-tests.git                a7113b67e63f83a9b321696ddd7042ccfad6c881
gb-test-roms                 https://github.com/retrio/gb-test-roms.git              c240dd7d700e5c0b00a7bbba52b53e4ee67b5f15
dmg-acid2                    https://github.com/mattcurrie/dmg-acid2.git             8a98ce731f96dde032ffb22ec36dc985d78fdb18
cgb-acid2                    https://github.com/mattcurrie/cgb-acid2.git             04c6ca40cf75b6a93513fe596de4ab797efaff97
mealybug-tearoom-tests       https://github.com/mattcurrie/mealybug-tearoom-tests.git 70e88fb90b59d19dfbb9c3ac36c64105202bb1f4
'

# the toolchain (GCC 16.2.0, binutils 2.47, uClibc-ng 1.0.59)
TOOLCHAIN_VERSION=1.3.2
TOOLCHAIN_BASE=https://github.com/axgdev/frog-toolchain/releases/download/v$TOOLCHAIN_VERSION
TOOLCHAIN_NAME_x86_64=toolchain-uclibc-static-x86_64-gcc16.2.0-binutils2.47-uclibc-ng1.0.59.tar.xz
TOOLCHAIN_SHA256_x86_64=8d4599a27ec2493ba56cc3940025973f86947569eeaed7e95836957649f4d88b
TOOLCHAIN_NAME_arm64=toolchain-uclibc-static-arm64-gcc16.2.0-binutils2.47-uclibc-ng1.0.59.tar.xz
TOOLCHAIN_SHA256_arm64=ff7e9742a9b6fbbfcf58394b92c0805c4a0a7bdf21592a546fb665e24ee60fc4

# Linux: frog2k-linux fetches the tag v7.1.4, takes away what the console
# does not need and puts its patches on; the sum is over the result (tree_sum)
LINUX_VERSION=7.1.4
LINUX_TAG_COMMIT=7a5cef0db4795d9d453a12e0f61b5b7634fc4d40
LINUX_TREE_SUM=847079c8659f58e0e19cc52b70d5d6157e584651ea27ec734a783823889aa9c5
# the untouched source, for those who want to compare
LINUX_URL=https://cdn.kernel.org/pub/linux/kernel/v7.x/linux-$LINUX_VERSION.tar.xz
LINUX_SHA256=1c63922a119675d38e3ae0f8f6ee07f15c41a786ab9ed66563749bb8c9a08e2e

# the C library that is linked into every program (source-bundle.sh)
UCLIBC_VERSION=1.0.59
UCLIBC_URL=https://downloads.uclibc-ng.org/releases/$UCLIBC_VERSION/uClibc-ng-$UCLIBC_VERSION.tar.xz
UCLIBC_SHA256=86c6f15971bfb14156850f2e36906dac5a69df7b3e688216d1aea09d2db54174
# how the toolchain and its C library are built, with the patches they get
TOOLCHAIN_REPO=https://github.com/axgdev/frog-toolchain.git
TOOLCHAIN_REV=984add9e5629405f2fa71d02ee3b87e1e9b4c393

tree_sum() { # tree_sum DIR: one sha256 over the names and contents of its files
	(cd "$1" && find . -type f ! -name .slimmed ! -name .patched ! -name '*.orig' ! -name '*.rej' |
		LC_ALL=C sort | tr '\n' '\0' | xargs -0 sha256sum | sha256sum | cut -c1-64)
}

# restore DIR COMMIT: the archive of tools/source-bundle.sh holds plain files, and
# the build works from git.  Makes DIR a repository with that one commit again,
# without a network.  The commit's number covers every file in DIR, so a file
# that is missing, new or changed is noticed here.  (DIR.files, the list of them, is only for
# the message, and for places where a link was unpacked as a file with its target.)
restore() {
	find "$IN/commits/${1#"$IN/"}" -name '*.commit' 2>/dev/null | LC_ALL=C sort -r | while read -r c; do
		sub=${c#"$IN/commits/"}
		restore_one "$IN/${sub%.commit}" "$c" || exit 1    # submodules first, the deepest before the others
	done && restore_one "$1" "$IN/commits/${1#"$IN/"}.commit" "$2"
}
restore_one() { # DIR FILE [COMMIT]
	[ ! -e "$1/.git" ] || return 0
	git init -q "$1" &&
		echo '* -text -ident -filter -working-tree-encoding' > "$1/.git/info/attributes" &&
		git -C "$1" update-index --index-info < "${2%.commit}.files" &&
		git -C "$1" -c advice.addEmbeddedRepo=false -c core.symlinks=false add -A -f . &&
		rest=$(git -C "$1" hash-object -t commit -w "$2") || { rm -rf "$1/.git"; return 1; }
	if [ "$rest" != "${3:-$rest}" ] || [ "$(git -C "$1" write-tree)" != "$(sed -n 's/^tree //p;q' "$2")" ]; then
		echo "$1: these are not the files of commit ${3:-$rest}:" >&2
		git -C "$1" ls-tree -r "$(git -C "$1" write-tree)" | diff "${2%.commit}.files" - | head -n 20 >&2
		rm -rf "$1/.git"
		return 1
	fi
	echo "$rest" > "$1/.git/shallow" && git -C "$1" update-ref --no-deref HEAD "$rest"
}

# checkout DIR URL COMMIT: a clone that stands at COMMIT (only that commit's files)
checkout() {
	if [ ! -e "$1/.git" ] && [ -f "$IN/commits/${1#"$IN/"}.commit" ]; then restore "$1" "$3" || return 1; fi
	if [ "$(git -C "$1" rev-parse HEAD 2>/dev/null)" != "$3" ]; then
		if [ ! -d "$1/.git" ]; then
			[ ! -e "$1" ] || { echo "$1 is there but is no git repository" >&2; return 1; }
			mkdir -p "$(dirname "$1")"
			rm -rf "$1.tmp"
			git clone -q --filter=blob:none --no-checkout "$2" "$1.tmp"
			mv "$1.tmp" "$1"
		fi
		git -C "$1" cat-file -e "$3^{commit}" 2>/dev/null || git -C "$1" fetch -q origin "$3"
		git -C "$1" checkout -q --detach "$3"
	fi
	[ ! -f "$1/.gitmodules" ] || git -C "$1" submodule update -q --init --recursive
	[ "$(git -C "$1" rev-parse HEAD)" = "$3" ] || { echo "$1 is not at $3" >&2; return 1; }
}
# The second address of the files whose first one is not at GitHub: the same
# files under the same names at a release of this project.  Some places
# (cloud containers, company networks) reach GitHub but not the first address.
# Which address a file came from does not matter: its sha256 decides.
INPUTS_URL=${FROG2000_INPUTS_URL:-https://github.com/acityinohio/Frog2000/releases/download/inputs-1}

download() { # download URL SHA256 FILE: checked on every use, verified before it gets its name
	case $2 in *[!0-9a-f]*|'') echo "$1: no sha256 for it in tools/pins.sh" >&2; return 1 ;; esac
	if [ -f "$3" ]; then
		[ "$(sha256sum "$3" | cut -c1-64)" != "$2" ] || return 0
		echo "$3: wrong sha256, fetched again" >&2
		rm -f "$3"
	fi
	mkdir -p "$(dirname "$3")" || return 1
	case $1 in https://github.com/*|https://raw.githubusercontent.com/*) set -- "$1" "$2" "$3" ;; *) set -- "$1" "$2" "$3" "$INPUTS_URL/${1##*/}" ;; esac
	for from in "$1" ${4:+"$4"}; do
		rm -f "$3.part"
		if ! curl --fail --location --silent --show-error --connect-timeout 30 --retry 4 --retry-delay 2 \
			-o "$3.part" "$from"; then
			echo "$from: not fetched" >&2
		elif [ "$(sha256sum "$3.part" | cut -c1-64)" != "$2" ]; then
			echo "$from: wrong sha256, thrown away" >&2
		else
			mv "$3.part" "$3"
			return
		fi
	done
	rm -f "$3.part"
	return 1
}
