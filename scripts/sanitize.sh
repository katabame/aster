#!/bin/sh
# Builds the unit tests with sanitizers and runs them:
#   scripts/sanitize.sh <llama.cpp source directory> [output directory]
# (libasan, libubsan and libtsan are needed. llama.cpp itself is not linked:
# these tests do not call it.)
set -eu
llama=$1
out=${2:-build-sanitize}
cd "$(dirname "$0")/.."
mkdir -p "$out"
sources=$(sed -n '/add_library(aster-input/,/)/p' CMakeLists.txt | grep -o 'src/[a-z0-9]*\.cpp')
failed=0
for kind in address,undefined thread; do
    program=$out/aster-test-${kind%%,*}
    # shellcheck disable=SC2086
    ${CXX:-g++} -std=c++20 -g -O1 -fsanitize="$kind" -fno-sanitize-recover=undefined \
        -Isrc -I"$llama/include" -I"$llama/ggml/include" -DASTER_SOURCE_DIR="\"$PWD\"" \
        $sources src/worker.cpp src/zenz.cpp src/localbackend.cpp src/evaluation.cpp src/test.cpp \
        -o "$program" -Wl,--unresolved-symbols=ignore-all -pthread
    echo "== $kind"
    "$program" || failed=1
done
exit $failed
