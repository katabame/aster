#!/bin/sh
# glslc that keeps what it made in $SHADER_CACHE_DIR: the shaders of llama.cpp take
# minutes, and ccache does not know glslc. build-package.sh has CMake take it for the
# real one. (packaging/windows/glslc-cached.cpp does the same on Windows.)
#
# A shader is taken from there if its text, all that is beside it (it may include any of
# that), the arguments and the version of glslc are the same. Anything unusual goes to glslc.
set -eu

glslc=${GLSLC:-/usr/bin/glslc}
out='' in='' options='' before=''
for arg; do
    case $before$arg in
    -o) before=-o; continue ;;
    -o*) if [ -n "$before" ]; then out=$arg; before=''; continue; fi ;;
    esac
    case $arg in
    -D* | -fshader-stage=* | --target-env=* | -O | -g) options="$options $arg" ;;
    -*) exec "$glslc" "$@" ;; # (-MD, too: one of each shader lists what it includes)
    *) [ -z "$in" ] || exec "$glslc" "$@"; in=$arg ;;
    esac
done
case ${SHADER_CACHE_DIR:+$out} in
*.spv) ;;
*) exec "$glslc" "$@" ;;
esac

dir=$(dirname "$in")
key=$({
    "$glslc" --version
    echo "$(basename "$in")$options"
    cat "$dir"/*.comp "$dir"/*.glsl
} | sha256sum | cut -d' ' -f1)
kept=$SHADER_CACHE_DIR/$key.spv
if [ -s "$kept" ] && cp "$kept" "$out"; then
    touch "$kept" # (build-package.sh deletes those that were not used)
    exit 0
fi
"$glslc" "$@"
# (Never half a file under its final name.)
cp "$out" "$kept.$$" && mv "$kept.$$" "$kept"
