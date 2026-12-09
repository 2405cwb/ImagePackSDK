#!/bin/sh
set -eu

sdk_root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
. /etc/os-release
if [ "${ID:-}" != ubuntu ] || [ "$(uname -m)" != x86_64 ]; then
    printf '%s\n' 'This release entry point requires Ubuntu x86-64.' >&2
    exit 1
fi

platform="ubuntu-${VERSION_ID:?}"
build_dir="$sdk_root/build-linux/$platform"
lib_dir="$sdk_root/SDK/lib/linux-x64/$platform/Release"
mkdir -p "$build_dir" "$lib_dir"
cd "$build_dir"

qmake -qt=5 "$sdk_root/ImagePackLinux.pro" "SDK_LIB_DIR=$lib_dir"
make -j"$(getconf _NPROCESSORS_ONLN)"
test -L "$lib_dir/libImagePack.so"
test -L "$lib_dir/libImagePack.so.1"
test -f "$lib_dir/libImagePack.so.1.1.1"
printf 'ImagePack Linux SDK: %s\n' "$lib_dir"
