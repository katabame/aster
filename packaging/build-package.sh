#!/bin/sh
# Builds a binary package of Aster inside a container of the target distro.
#
#   packaging/build-package.sh <fedora|ubuntu|arch> <version> <output-dir>
#
# Run it from a git checkout of Aster as root (it installs build
# dependencies). The source tarball is made with `git archive HEAD`.
#
# $CCACHE_DIR: where to keep what the compiler made (most of all llama.cpp),
# to be used again by a later run. $SHADER_CACHE_DIR: the same for the shaders.
set -eu

distro=$1
version=$2
out=$(realpath -m "$3")

case $version in
*[!0-9A-Za-z.+~]* | "") echo "invalid version: $version" >&2; exit 2 ;;
esac

src=$(pwd)
cd /
# (Always the same directory, and none in it with the version in its name if it can be
# helped: ccache goes by the command line, paths included.)
work=/var/tmp/aster-package
rm -rf "$work"
mkdir -p "$work" "$out"
ccache=
if [ -n "${CCACHE_DIR:-}" ]; then
    ccache=ccache
    mkdir -p "$CCACHE_DIR"
    export CCACHE_DIR CMAKE_C_COMPILER_LAUNCHER=ccache CMAKE_CXX_COMPILER_LAUNCHER=ccache
    # (rpmbuild has the version in its paths: relative ones do not.)
    export CCACHE_BASEDIR="$work" CCACHE_NOHASHDIR=1
fi
# The GPU, through Vulkan. (ARM boards have few that are faster than their processor.)
vulkan=
[ "$(uname -m)" != x86_64 ] || vulkan=1
if [ -n "$vulkan" ] && [ -n "${SHADER_CACHE_DIR:-}" ]; then
    mkdir -p "$SHADER_CACHE_DIR" "$work/bin"
    cp "$src/packaging/glslc-cached.sh" "$work/bin/glslc"
    touch "$work/started"
    export SHADER_CACHE_DIR VULKAN_SDK="$work" # (CMake looks for glslc in its bin first)
fi
tarball="aster-${version}.tar.gz"

# Source tarball of HEAD. The checkout may belong to another user than the
# container's root, which git refuses without safe.directory.
make_tarball() {
    git config --global --add safe.directory "$src"
    git -C "$src" archive --format=tar.gz --prefix="aster-${version}/" -o "$1/$tarball" HEAD
}

# (What ccache shows at the end is of this run then.)
count_anew() { [ -z "$ccache" ] || ccache --zero-stats > /dev/null; }

build_fedora() {
    dnf install -y --setopt=install_weak_deps=False \
        git rpm-build cmake gcc-c++ extra-cmake-modules fcitx5-devel \
        qt6-qtbase-devel desktop-file-utils $ccache \
        ${vulkan:+vulkan-headers vulkan-loader-devel glslc spirv-headers-devel}
    count_anew
    make_tarball "$work"
    mkdir -p "$work/rpmbuild/SOURCES"
    cp "$work/$tarball" "$work/rpmbuild/SOURCES/"
    rpmbuild -bb \
        --define "_topdir $work/rpmbuild" \
        --define "version_override ${version}" \
        "$src/packaging/fedora/fcitx5-aster.spec"
    for rpm in "$work"/rpmbuild/RPMS/*/*.rpm; do
        case $rpm in *-debuginfo-* | *-debugsource-*) continue ;; esac
        cp "$rpm" "$out/"
    done
}

build_ubuntu() {
    export DEBIAN_FRONTEND=noninteractive
    apt-get update
    apt-get install -y --no-install-recommends \
        git ca-certificates curl cmake g++ pkg-config extra-cmake-modules dpkg-dev file \
        libfcitx5core-dev libfcitx5config-dev libfcitx5utils-dev fcitx5-modules-dev \
        qt6-base-dev $ccache ${vulkan:+libvulkan-dev glslc spirv-headers}
    count_anew
    make_tarball "$work"
    mkdir "$work/source"
    tar -xzf "$work/$tarball" -C "$work/source" --strip-components=1
    cmake -S "$work/source" -B "$work/build" \
        -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_BUILD_TYPE=Release -DASTER_VERSION="${version}" \
        -DASTER_VULKAN="${vulkan:-OFF}" -DASTER_BUILD_SETTINGS=ON
    cmake --build "$work/build" -j"$(nproc)"
    "$work/build/aster-test"
    QT_QPA_PLATFORM=offscreen "$work/build/aster-settings-test"
    (cd "$work/build" && cpack -G DEB)
    . /etc/os-release
    for deb in "$work"/build/*.deb; do
        arch=$(dpkg --print-architecture)
        name=$(basename "$deb" "_$arch.deb")
        cp "$deb" "$out/${name}_ubuntu${VERSION_ID}_$arch.deb"
    done
}

build_arch() {
    pacman -Syu --noconfirm --needed git base-devel cmake extra-cmake-modules fcitx5 curl qt6-base $ccache \
        vulkan-headers vulkan-icd-loader shaderc spirv-headers
    count_anew
    id builder >/dev/null 2>&1 || useradd -m builder
    mkdir -p "$work/pkg"
    make_tarball "$work/pkg"
    sed "s/^pkgver=.*/pkgver=${version}/" "$src/packaging/arch/PKGBUILD" > "$work/pkg/PKGBUILD"
    chown -R builder "$work/pkg" ${ccache:+"$CCACHE_DIR"} ${SHADER_CACHE_DIR:+"$SHADER_CACHE_DIR"}
    (cd "$work/pkg" && su builder -c "MAKEFLAGS=-j$(nproc) makepkg --noconfirm")
    cp "$work"/pkg/*.pkg.tar.zst "$out/"
}

case $distro in
fedora) build_fedora ;;
ubuntu) build_ubuntu ;;
arch) build_arch ;;
*) echo "unknown distro: $distro" >&2; exit 2 ;;
esac

[ -z "$ccache" ] || ccache --show-stats
if [ -e "$work/started" ]; then # (what this version does not use is of an older one)
    find "$SHADER_CACHE_DIR" -type f ! -newer "$work/started" -delete
    echo "shaders kept: $(find "$SHADER_CACHE_DIR" -type f | wc -l), $(du -sh "$SHADER_CACHE_DIR" | cut -f1)"
fi
ls -l "$out"
