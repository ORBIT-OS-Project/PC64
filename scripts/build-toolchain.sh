#!/bin/sh
set -eu

BINUTILS_VERSION=2.42
BINUTILS_SHA256=f6e4d41fd5fc778b06b7891457b3620da5ecea1006c6a4a41ae998109f85a800
GCC_VERSION=14.2.0
GCC_SHA256=a7b39bc69cbf9e25826c5a60ab26477001f7c08d85cec04bc0e29cabed6f3cc9

PROJECT_ROOT=${PROJECT_ROOT:-$(pwd)}
TOOLCHAIN_TARGET=${TOOLCHAIN_TARGET:?TOOLCHAIN_TARGET must be x86_64-elf}

HOST_CFLAGS=${ORBIT_HOST_CFLAGS:-"-O2 -g"}
HOST_CXXFLAGS=${ORBIT_HOST_CXXFLAGS:-"-O2 -g -std=gnu++11"}
export CFLAGS=$HOST_CFLAGS
export CXXFLAGS=$HOST_CXXFLAGS
export CFLAGS_FOR_BUILD=$HOST_CFLAGS
export CXXFLAGS_FOR_BUILD=$HOST_CXXFLAGS
# Host compiler commands may be distro-provided ccache wrappers.  A toolchain
# bootstrap must not depend on an external cache directory being writable.
export CCACHE_DISABLE=1

if [ "$TOOLCHAIN_TARGET" != x86_64-elf ]; then
    echo "Unsupported toolchain target: $TOOLCHAIN_TARGET" >&2
    exit 2
fi

TOOLCHAIN_DIR=${TOOLCHAIN_DIR:-"$PROJECT_ROOT/toolchain/$TOOLCHAIN_TARGET"}
TOOLCHAIN_CACHE_DIR=${TOOLCHAIN_CACHE_DIR:-"$PROJECT_ROOT/.cache/toolchain"}
BUILD_DIR=${TOOLCHAIN_BUILD_DIR:-"$PROJECT_ROOT/build/toolchain/$TOOLCHAIN_TARGET"}
JOBS=${JOBS:-}
if [ -z "$JOBS" ]; then
    JOBS=$(getconf _NPROCESSORS_ONLN 2>/dev/null || printf '1')
fi

if [ "$#" -ne 0 ]; then
    echo "Usage: $0" >&2
    exit 2
fi

GCC="$TOOLCHAIN_DIR/bin/$TOOLCHAIN_TARGET-gcc"
LD="$TOOLCHAIN_DIR/bin/$TOOLCHAIN_TARGET-ld"
READY="$TOOLCHAIN_DIR/.ready"
if [ -f "$READY" ] && [ -x "$GCC" ] && [ -x "$LD" ]; then
    echo "Toolchain already exists at $TOOLCHAIN_DIR"
    exit 0
fi

for command in cc c++ make tar xz sha256sum; do
    if ! command -v "$command" >/dev/null 2>&1; then
        echo "Required host command not found: $command" >&2
        exit 1
    fi
done
if command -v curl >/dev/null 2>&1; then
    DOWNLOADER=curl
elif command -v wget >/dev/null 2>&1; then
    DOWNLOADER=wget
else
    echo "Either curl or wget is required to download toolchain sources" >&2
    exit 1
fi

mkdir -p "$TOOLCHAIN_CACHE_DIR" "$BUILD_DIR" "$TOOLCHAIN_DIR"

download() {
    url=$1
    destination=$2
    checksum=$3

    if [ -f "$destination" ] && printf '%s  %s\n' "$checksum" "$destination" | sha256sum -c - >/dev/null 2>&1; then
        echo "Using cached $(basename "$destination")"
        return
    fi

    rm -f "$destination.tmp"
    echo "Downloading $url"
    if [ "$DOWNLOADER" = curl ]; then
        curl --fail --location --retry 3 --output "$destination.tmp" "$url"
    else
        wget --tries=3 --output-document="$destination.tmp" "$url"
    fi
    printf '%s  %s\n' "$checksum" "$destination.tmp" | sha256sum -c -
    mv "$destination.tmp" "$destination"
}

BINUTILS_ARCHIVE="$TOOLCHAIN_CACHE_DIR/binutils-$BINUTILS_VERSION.tar.xz"
GCC_ARCHIVE="$TOOLCHAIN_CACHE_DIR/gcc-$GCC_VERSION.tar.xz"
download "https://ftp.gnu.org/gnu/binutils/binutils-$BINUTILS_VERSION.tar.xz" \
    "$BINUTILS_ARCHIVE" "$BINUTILS_SHA256"
download "https://ftp.gnu.org/gnu/gcc/gcc-$GCC_VERSION/gcc-$GCC_VERSION.tar.xz" \
    "$GCC_ARCHIVE" "$GCC_SHA256"

BINUTILS_SOURCE="$BUILD_DIR/binutils-$BINUTILS_VERSION"
GCC_SOURCE="$BUILD_DIR/gcc-$GCC_VERSION"

extract() {
    archive=$1
    source=$2

    [ -f "$source/.orbit-extracted" ] && return
    rm -rf "$source"
    tar -xf "$archive" -C "$BUILD_DIR"
    touch "$source/.orbit-extracted"
}

configure() {
    build=$1
    source=$2
    shift 2

    [ -f "$build/Makefile" ] && return
    rm -rf "$build"
    mkdir -p "$build"
    (
        cd "$build"
        "$source/configure" --target="$TOOLCHAIN_TARGET" \
            --prefix="$TOOLCHAIN_DIR" "$@"
    )
}

make_parallel() {
    build=$1
    shift
    make -C "$build" -j"$JOBS" \
        CFLAGS="$HOST_CFLAGS" CXXFLAGS="$HOST_CXXFLAGS" \
        CFLAGS_FOR_BUILD="$HOST_CFLAGS" CXXFLAGS_FOR_BUILD="$HOST_CXXFLAGS" \
        "$@"
}

extract "$BINUTILS_ARCHIVE" "$BINUTILS_SOURCE"
extract "$GCC_ARCHIVE" "$GCC_SOURCE"

BINUTILS_BUILD="$BUILD_DIR/build-binutils"
configure "$BINUTILS_BUILD" "$BINUTILS_SOURCE" \
    --disable-nls \
    --disable-werror
make_parallel "$BINUTILS_BUILD"
make -C "$BINUTILS_BUILD" install

export PATH="$TOOLCHAIN_DIR/bin:$PATH"
GCC_BUILD="$BUILD_DIR/build-gcc"
configure "$GCC_BUILD" "$GCC_SOURCE" \
    --enable-languages=c \
    --without-headers \
    --disable-nls \
    --disable-shared \
    --disable-threads \
    --disable-libssp \
    --disable-libquadmath \
    --disable-libatomic \
    --disable-libgomp \
    --disable-multilib
make_parallel "$GCC_BUILD" \
    all-gcc all-target-libgcc
make -C "$GCC_BUILD" install-gcc install-target-libgcc

if [ ! -x "$GCC" ] || [ ! -x "$LD" ]; then
    echo "Toolchain installation did not produce the expected compiler and linker" >&2
    exit 1
fi
touch "$READY"
echo "Built $TOOLCHAIN_TARGET toolchain at $TOOLCHAIN_DIR"
