#!/bin/sh
# Builds a binary package of Aster inside a container of the target distro.
#
#   packaging/build-package.sh <fedora|ubuntu|arch> <version> <output-dir>
#
# Run it from a git checkout of Aster as root (it installs build
# dependencies). The source tarball is made with `git archive HEAD`.
#
# $CCACHE_DIR: where to keep what the compiler made (most of all llama.cpp,
# for Ubuntu and Arch), to be used again by a later run.
set -eu

distro=$1
version=$2
out=$(realpath -m "$3")

case $version in
*[!0-9A-Za-z.+~]* | "") echo "invalid version: $version" >&2; exit 2 ;;
esac

src=$(pwd)
cd /
# (Always the same directory: ccache goes by the command line, paths included.)
work=/var/tmp/aster-package
rm -rf "$work"
mkdir -p "$work" "$out"
ccache=
if [ -n "${CCACHE_DIR:-}" ] && [ "$distro" != fedora ]; then
    ccache=ccache
    mkdir -p "$CCACHE_DIR"
    export CCACHE_DIR CMAKE_C_COMPILER_LAUNCHER=ccache CMAKE_CXX_COMPILER_LAUNCHER=ccache
fi
tarball="aster-${version}.tar.gz"

# Source tarball of HEAD. The checkout may belong to another user than the
# container's root, which git refuses without safe.directory.
make_tarball() {
    git config --global --add safe.directory "$src"
    git -C "$src" archive --format=tar.gz --prefix="aster-${version}/" -o "$1/$tarball" HEAD
}

build_fedora() {
    dnf install -y --setopt=install_weak_deps=False \
        git rpm-build cmake gcc-c++ extra-cmake-modules fcitx5-devel llama-cpp-devel \
        qt6-qtbase-devel desktop-file-utils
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

# Debian/Ubuntu ship llama.cpp in a private directory (not meant for other
# programs) and an older release, so the package bundles llama.cpp like Arch.
build_ubuntu() {
    export DEBIAN_FRONTEND=noninteractive
    apt-get update
    apt-get install -y --no-install-recommends \
        git ca-certificates curl cmake g++ pkg-config extra-cmake-modules dpkg-dev file \
        libfcitx5core-dev libfcitx5config-dev libfcitx5utils-dev fcitx5-modules-dev \
        qt6-base-dev $ccache
    make_tarball "$work"
    tar -xzf "$work/$tarball" -C "$work"
    cmake -S "$work/aster-${version}" -B "$work/build" \
        -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_BUILD_TYPE=Release -DASTER_VERSION="${version}" \
        -DASTER_BUNDLED_LLAMA=ON -DASTER_BUILD_SETTINGS=ON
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
    pacman -Syu --noconfirm --needed git base-devel cmake extra-cmake-modules fcitx5 curl qt6-base $ccache
    id builder >/dev/null 2>&1 || useradd -m builder
    mkdir -p "$work/pkg"
    make_tarball "$work/pkg"
    sed "s/^pkgver=.*/pkgver=${version}/" "$src/packaging/arch/PKGBUILD" > "$work/pkg/PKGBUILD"
    chown -R builder "$work/pkg" ${ccache:+"$CCACHE_DIR"}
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
ls -l "$out"
