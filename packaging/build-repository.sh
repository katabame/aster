#!/bin/bash
# Makes what dnf, apt and pacman install and update Aster from, out of the packages of a
# few releases: all of https://aster.kataba.me/, as files.
#
#   packaging/build-repository.sh <releases> <output-dir> < <private key>
#
# <releases> has a directory for each version, with the packages attached to its release.
# Run it from a checkout of Aster, as root in a container of Fedora 45 (it installs the
# tools of all three). The key is that of packaging/repository/aster.asc.
set -euo pipefail

releases=$(realpath "$1")
out=$(realpath -m "$2")
files=$(realpath "$(dirname "$0")/repository")
# Where it is served ($ASTER_REPOSITORY: for tests).
url=https://aster.kataba.me
served=${ASTER_REPOSITORY:-$url}

# The names that apt knows the versions of Ubuntu by.
declare -A suites=([26.04]=resolute [26.10]=stonking)

dnf install -y -q --setopt=install_weak_deps=False --setopt=minrate=102400 --setopt=timeout=30 \
    createrepo_c rpm-sign apt-utils pacman gnupg2 curl < /dev/null

GNUPGHOME=$(mktemp -d)
export GNUPGHOME GPG_TTY=/dev/null
trap 'gpgconf --kill all; rm -rf "$GNUPGHOME"' EXIT
gpg --batch --quiet --import # (from the standard input)
fingerprint() { gpg --batch --with-colons "$@" | awk -F: '$1 == "fpr" { print $10; exit }'; }
key=$(fingerprint --list-secret-keys)
if [ -z "$key" ] || [ "$key" != "$(fingerprint --show-keys "$files/aster.asc")" ]; then
    echo "The key is not that of packaging/repository/aster.asc" >&2
    exit 1
fi

rm -rf "$out"
mkdir -p "$out"
install -m 644 "$files"/{aster.asc,aster.repo,index.html,preview.png} "$files/../../data/fcitx-aster.svg" "$out/"
# (The page links to the installers for Windows of the newest release.)
version=$(basename -a "$releases"/*/ | sort -V | tail -1)
sed -i "s/@VERSION@/$version/g" "$out/index.html"

# Fedora: dnf checks the signature in each package. Signing makes another file of it every
# time, so what is served already stays as it is: a computer that has read the list, and
# not again since, knows its checksum.
rpmkeys --import "$files/aster.asc"
header() { rpm -qp --qf '%{SHA256HEADER}' "$1"; } # (the same before and after signing)
for rpm in "$releases"/*/*.rpm; do
    name=$(basename "$rpm")
    [[ $name =~ \.fc([0-9]+)\.([a-z0-9_]+)\.rpm$ ]]
    path=fedora/${BASH_REMATCH[1]}/${BASH_REMATCH[2]}
    mkdir -p "$out/$path"
    if curl -fsSL --retry 2 -o "$out/$path/$name" "$served/$path/$name" 2> /dev/null &&
        rpmkeys --checksig "$out/$path/$name" > /dev/null &&
        [ "$(header "$out/$path/$name")" = "$(header "$rpm")" ]; then
        echo "as served: $name"
    else
        install -m 644 "$rpm" "$out/$path/$name"
        rpmsign --addsign --key-id="$key" "$out/$path/$name" > /dev/null
        rpmkeys --checksig "$out/$path/$name"
    fi
done
for dir in "$out"/fedora/*/*; do
    createrepo_c --quiet "$dir"
    gpg --batch --armor --detach-sign "$dir/repodata/repomd.xml"
done

# Ubuntu: apt checks the signature of the list, which has the checksums of the packages.
mkdir -p "$out/ubuntu"
cd "$out/ubuntu"
for deb in "$releases"/*/*.deb; do
    [[ $deb =~ _ubuntu([0-9.]+)_[a-z0-9]+\.deb$ ]]
    install -Dm 644 -t "pool/${suites[${BASH_REMATCH[1]}]}" "$deb"
done
for suite in "${suites[@]}"; do
    for arch in amd64 arm64; do
        list=dists/$suite/main/binary-$arch/Packages
        mkdir -p "$(dirname "$list")"
        apt-ftparchive --arch "$arch" packages "pool/$suite" > "$list"
        gzip -9nk "$list"
    done
    apt-ftparchive -o APT::FTPArchive::Release::Origin=Aster \
        -o APT::FTPArchive::Release::Label=Aster \
        -o APT::FTPArchive::Release::Suite="$suite" \
        -o APT::FTPArchive::Release::Codename="$suite" \
        -o APT::FTPArchive::Release::Architectures="amd64 arm64" \
        -o APT::FTPArchive::Release::Components=main \
        release "dists/$suite" > "$GNUPGHOME/Release"
    install -m 644 "$GNUPGHOME/Release" "dists/$suite/Release"
    gpg --batch --clearsign --output "dists/$suite/InRelease" "dists/$suite/Release"
    gpg --batch --armor --detach-sign --output "dists/$suite/Release.gpg" "dists/$suite/Release"
    {
        printf 'Types: deb\nURIs: %s/ubuntu\nSuites: %s\nComponents: main\nSigned-By:\n' "$url" "$suite"
        sed 's/^$/./; s/^/ /' "$files/aster.asc"
    } > "$suite.sources"
done

# Arch Linux: pacman checks the signature next to each package. (With one of the list, too,
# it would stop updating the whole system while only one of the two is the new one.)
install -Dm 644 -t "$out/arch/x86_64" "$releases"/*/*.pkg.tar.zst
cd "$out/arch/x86_64"
for package in *.pkg.tar.zst; do
    gpg --batch --detach-sign "$package"
done
newest=$(printf '%s\n' *.pkg.tar.zst | sort -V | tail -n 1)
repo-add --quiet --include-sigs aster.db.tar.zst "$newest"

chmod -R u=rwX,go=rX "$out"
du -sh "$out"
