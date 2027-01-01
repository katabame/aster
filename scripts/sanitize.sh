#!/bin/sh
# Builds the unit tests with sanitizers and runs them:
#   scripts/sanitize.sh <llama.cpp source directory> [output directory]
# (libasan, libubsan and libtsan are needed. llama.cpp itself is not linked:
# these tests do not call it.) The files of both builds compile in parallel.
set -eu
llama=$(realpath "$1")
out=${2:-build-sanitize}
cd "$(dirname "$0")/.."
mkdir -p "$out"
out=$(realpath "$out")
sources="$(sed -n '/add_library(aster-input/,/)/p; /add_library(aster-core/,/)/p' CMakeLists.txt |
    grep -o 'src/[a-z0-9]*\.cpp\|third_party/[a-z/]*\.c') $(echo src/test*.cpp)"
kinds="address,undefined thread"
flags() { echo "-std=c++20 -g -O1 -fsanitize=$1 -fno-sanitize-recover=undefined"; }

# One line per object, "<kind> <source>", compiled by sh -c with the output
# and llama.cpp directories before them.
for kind in $kinds; do
    mkdir -p "$out/${kind%%,*}"
    for source in $sources; do
        echo "$kind $source"
    done
done | xargs -P "$(nproc)" -L 1 sh -c '
    out=$1 llama=$2 kind=$3 source=$4
    case $source in # (g++ makes C++ of C)
    *.c) compiler=${CC:-gcc} ;;
    *) compiler="${CXX:-g++} -std=c++20" ;;
    esac
    # shellcheck disable=SC2086
    exec $compiler -g -O1 -fsanitize="$kind" -fno-sanitize-recover=undefined \
        -Isrc -Ithird_party/monocypher -Ithird_party/puff -I"$llama/include" -I"$llama/ggml/include" -DASTER_SOURCE_DIR="\"$PWD\"" \
        -c "$source" -o "$out/${kind%%,*}/$(basename "${source%.*}").o"' sh "$out" "$llama"

failed=0
for kind in $kinds; do
    program=$out/aster-test-${kind%%,*}
    objects=$(for source in $sources; do echo "$out/${kind%%,*}/$(basename "${source%.*}").o"; done)
    # shellcheck disable=SC2046,SC2086
    ${CXX:-g++} $(flags "$kind") -o "$program" $objects \
        -Wl,--unresolved-symbols=ignore-all -pthread
    echo "== $kind"
    "$program" || failed=1
done
exit $failed
