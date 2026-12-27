#!/bin/bash
# Installs Aster from the repository, in new containers and with the commands that its page
# tells people (packaging/repository/index.html), goes back to the version before, and
# updates it along with the system.
#
#   packaging/test-repository.sh <directory|URL> [fedora|ubuntu-26.04|ubuntu-26.10|arch]...
#
# A directory is what build-repository.sh made: it is served from here meanwhile. Needs
# podman or docker. $ASTER_DATA: a directory with the model and the dictionary, to convert
# something, too.
set -euo pipefail

here=$(dirname "$(realpath "$0")")
url=https://aster.kataba.me
key=$(sed -n 's/^sudo pacman-key --lsign-key //p' "$here/repository/index.html")
engine=$(command -v docker || command -v podman)
work=$(mktemp -d)
trap 'kill $(jobs -p) 2> /dev/null || true; rm -rf "$work"' EXIT

served=$1
shift
limit=${ASTER_LIMIT:-300} # seconds for each try (all of it takes about 80)
[ $# -gt 0 ] || set -- fedora ubuntu-26.04 ubuntu-26.10 arch
if [ -d "$served" ]; then
    # (The same files, but for those that name the server.)
    cp -as "$(realpath "$served")" "$work/site"
    served=http://127.0.0.1:8429
    sed -i "s|$url|$served|" "$work"/site/aster.repo "$work"/site/ubuntu/*.sources
    python3 -m http.server --bind 127.0.0.1 --directory "$work/site" 8429 > "$work/server.log" 2>&1 &
    curl -fs --retry 10 --retry-connrefused -o /dev/null "$served/aster.asc"
fi

versions=$(curl -fsS "$served/ubuntu/dists/resolute/main/binary-amd64/Packages" |
    sed -n 's/^Version: //p' | sort -V)
new=$(tail -n 1 <<< "$versions")
former=$(tail -n 2 <<< "$versions" | head -n 1)

# What the page tells to do on one of them, in a shell without sudo, answering yes.
commands() {
    printf 'sudo() { "$@"; }\n'
    sed -n "/<pre id=\"$1\">/,/<\/pre>/p" "$here/repository/index.html" |
        sed "s/<[^>]*>//g; s/&lt;/</g; s/&gt;/>/g; s/&amp;/\&/g; s|$url|$served|g"
}
for distro in fedora ubuntu arch; do
    commands $distro > "$work/$distro.sh"
    # (README.md is to tell the same.)
    served=$url commands $distro | tail -n +2 | while read -r line; do
        grep -qF -- "$line" "$here/../README.md" || echo "::warning::README.md does not tell: $line"
    done
done

cat > "$work/common.sh" <<'END'
set -euo pipefail
fail() { echo "FAIL $*"; exit 1; }
# The version that is there, where its signature was seen to be right, and that it runs.
check() {
    [ "$(installed)" = "$1" ] || fail "version $(installed), not $1"
    find /usr -type f \( -name aster-cli -o -name aster-settings -o -name aster.so -o \
        -path '*/aster/*.so*' \) -print0 | xargs -0 ldd > /tmp/libraries
    ! grep 'not found' /tmp/libraries || fail "libraries of $1"
    aster-cli --help > /dev/null || fail "aster-cli of $1"
    [ ! -d /data/aster ] || [ "$1" != "$new" ] ||
        XDG_DATA_HOME=/data aster-cli きょうはいいてんきですね | grep -q '1\. 今日はいい天気ですね' ||
        fail "converting"
    echo "ok $1${2:+, $2}"
}
END

cat > "$work/run-fedora.sh" <<'END'
. /test/common.sh
installed() { rpm -q --qf '%{VERSION}' fcitx5-aster; }
printf 'max_parallel_downloads=10\nminrate=102400\ntimeout=30\ninstall_weak_deps=False\n' >> /etc/dnf/dnf.conf
dnf install -y dnf5-plugins findutils # (every installed Fedora has them)
bash -e /test/fedora.sh < <(yes)
rpm -qi fcitx5-aster | tr -d ' ' | grep -qi "${key: -16}" || fail "signature"
check "$new" "new"
if [ "$former" != "$new" ]; then
    # (Without what it needs: that of 0.24 is 2 GiB.)
    rpm -U --oldpackage --nodeps "$served/fedora/45/x86_64/fcitx5-aster-$former-1.fc45.x86_64.rpm"
    [ "$(installed)" = "$former" ] || fail "going back"
    dnf upgrade -y
    check "$new" "updated from $former"
fi
END

cat > "$work/run-ubuntu.sh" <<'END'
. /test/common.sh
export DEBIAN_FRONTEND=noninteractive
installed() { dpkg-query -W -f '${Version}' fcitx5-aster; }
if [ -n "$azure" ]; then # (the mirror next to GitHub's computers)
    sed -i 's|^URIs: http://archive.ubuntu.com|URIs: http://azure.archive.ubuntu.com|' /etc/apt/sources.list.d/ubuntu.sources
fi
printf 'APT::Install-Recommends "0";\nAcquire::Retries "3";\n' > /etc/apt/apt.conf.d/99-test
apt-get update
apt-get install -y wget lsb-release ca-certificates # (every Ubuntu desktop has them)
bash -e /test/ubuntu.sh < <(yes) 2>&1 | tee /tmp/log
# (apt would go on after a warning, and "yes" answers whatever it asks.)
! grep -E '^(W|E|Err):|NO_PUBKEY|cannot be authenticated' /tmp/log || fail "signature"
check "$new" "new"
if [ "$former" != "$new" ]; then
    apt-get install -y --allow-downgrades "fcitx5-aster=$former"
    check "$former" "gone back"
    apt-get update
    apt-get upgrade -y
    check "$new" "updated from $former"
fi
END

cat > "$work/run-arch.sh" <<'END'
. /test/common.sh
installed() { pacman -Q fcitx5-aster | sed 's/.* //; s/-1$//'; }
# (pacman cannot set up its sandbox in a container.)
sed -i 's/^#\?DisableSandbox.*//; s/^\[options\]/&\nDisableSandbox/' /etc/pacman.conf
pacman-key --init
pacman-key --populate archlinux
bash -e /test/arch.sh < <(yes)
pacman -Qi fcitx5-aster | grep -q '^Validated By *: Signature$' || fail "signature"
check "$new" "new"
if [ "$former" != "$new" ]; then
    pacman -U --noconfirm "$served/arch/x86_64/fcitx5-aster-$former-1-x86_64.pkg.tar.zst"
    check "$former" "gone back"
    pacman -Syu --noconfirm
    check "$new" "updated from $former"
fi
END

for distro in "$@"; do
    case $distro in
    fedora) image=registry.fedoraproject.org/fedora:45 ;;
    ubuntu-*) image=docker.io/library/ubuntu:${distro#ubuntu-} ;;
    arch) image=docker.io/library/archlinux:latest ;;
    esac
    # (Three times, if need be: a mirror of the distribution may fail, or be slow. The limit is
    # within the container: when that program ends, all of it does. From outside, only the
    # client would be told, and wait for the end all the same.)
    for _ in 1 2 3; do
        timeout -k 10 $((limit + 120)) "$engine" run --rm --network host --security-opt label=disable \
            -v "$work:/test:ro" ${ASTER_DATA:+-v "$ASTER_DATA:/data/aster:ro"} \
            -e new="$new" -e former="$former" -e served="$served" -e key="$key" \
            -e azure="${GITHUB_ACTIONS:-}" \
            "$image" timeout -k 10 "$limit" bash "/test/run-${distro%-*}.sh" > "$work/$distro.log" 2>&1 &&
            touch "$work/$distro.ok" && break
        status=$?
        [ $status -ne 124 ] && [ $status -ne 137 ] ||
            echo "(ended after $limit s: too slow)" | tee -a "$work/$distro.log" | sed "s/^/$distro: /"
    done &
    runs+=($!)
done
wait "${runs[@]}" || true

result=0
for distro in "$@"; do
    if [ -e "$work/$distro.ok" ]; then
        echo "$distro: $(sed -n 's/^ok //p' "$work/$distro.log" | paste -sd ';' | sed 's/;/; /g')"
    else
        result=1
        echo "$distro: FAILED"
        tail -n 40 "$work/$distro.log" | sed 's/^/    /'
    fi
done
exit $result
