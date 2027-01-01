#!/bin/bash
# Builds the Windows installer. Runs on Windows (Git Bash) with Visual Studio,
# CMake, Python and Inno Setup:
#
#   packaging/windows/build-installer.sh <version> <outdir>
#
# for the processor it runs on: x64, or ARM (which applications for x64 run
# on, too). Builds the 64-bit text service and conversion server and the 32-bit
# text service (for 32-bit applications), then packs them with the model and the
# dictionaries. It runs no tests: CI does, on the same sources.
# $ASTER_MODEL_CACHE: a directory to keep the downloaded model in, and
# $ASTER_DATA_CACHE: one for what the dictionaries are made from. It builds in
# build/ and build32/, as CI does: with ccache, what CI compiled is used again
# (see build.ps1).
set -euo pipefail

if [ $# -ne 2 ]; then
    echo "usage: $0 <version> <outdir>" >&2
    exit 2
fi
version=$1
outdir=$2
case $version in
*[!0-9.]* | "" | .* | *.) echo "invalid version: $version" >&2; exit 2 ;;
esac

model_url=https://huggingface.co/Miwa-Keita/zenz-v3.2-small-gguf/resolve/ef3e66e3665fe6a19598e6578e9b88a994b647fd/ggml-model-Q5_K_M.gguf
model_sha256=29c223d4c23327b80fd13ebb5ab2555057a46317997d5da391584ffbef0db673

case $(pwsh -NoProfile -Command '"$([Runtime.InteropServices.RuntimeInformation]::OSArchitecture)"') in
Arm64*) arch=arm64 build_dir=build-arm64 ;;
*) arch=x64 build_dir=build ;;
esac

src=$(pwd)
work=${ASTER_WORK:-$src/build-windows}
cache=${ASTER_MODEL_CACHE:-$work}
stage=$work/stage
mkdir -p "$work" "$cache" "$outdir"
outdir=$(cd "$outdir" && pwd) # ISCC resolves relative paths against the script

model=$cache/zenz-v3.2-small.gguf
if ! echo "$model_sha256  $model" | sha256sum -c --status 2>/dev/null; then
    echo "Downloading the model..."
    curl -fL --retry 3 -o "$model.part" "$model_url"
    mv "$model.part" "$model"
fi
echo "$model_sha256  $model" | sha256sum -c

[ "$arch" = arm64 ] || bash "$src/packaging/windows/get-vulkan.sh"

echo "Building ($arch)..."
build=$(cygpath -w "$src/packaging/windows/build.ps1")
pwsh -NoProfile -File "$build" -Arch "$arch" -BuildDir "$build_dir" -Version "$version" -NoTests
echo "Building the text service (32-bit)..."
pwsh -NoProfile -File "$build" -Arch x86 -BuildDir build32 -Version "$version" -NoTests

echo "Staging..."
rm -rf "$stage"
mkdir -p "$stage/x86" "$stage/data" "$stage/licenses"
python "$src/packaging/windows/build-data.py" "$stage/data" --mozc "$work/mozc" \
    ${ASTER_DATA_CACHE:+--cache "$ASTER_DATA_CACHE"}
mv "$stage/data/dictionary-LICENSE.txt" "$stage/licenses/dictionary-LICENSE.txt"
mv "$stage/data/mozc-LICENSE.txt" "$stage/licenses/mozc-LICENSE.txt"
for name in emoji-shortcodes kanji-parts mozc-extras postal-codes romaji-azik strokes synonyms translations wiktionary-meanings; do
    cp "$src/data/$name.tsv" "$stage/data/"
    cp "$src/data/$name-LICENSE.txt" "$stage/licenses/"
done
cp "$src"/data/{notation,latin-names,english-names,chords-standard,usage-notes,corrections}.tsv "$stage/data/" # (made for Aster)
cp "$src/data/towns.tsv" "$stage/data/" # (of the same data as postal-codes.tsv)
for license in english ejdict wordnet names; do
    mv "$stage/data/$license-LICENSE.txt" "$stage/licenses/$license-LICENSE.txt"
done
cp "$model" "$stage/data/zenz-v3.2-small.gguf"
cp "$src/$build_dir/"{aster.dll,aster-server.exe,aster-settings.exe} "$stage/"
cp "$src/build32/aster.dll" "$stage/x86/"
cp "$src/LICENSE" "$stage/licenses/Aster-LICENSE.txt"
cp "$src/$build_dir/_deps/llama-src/LICENSE" "$stage/licenses/llama.cpp-LICENSE.txt"
[ "$arch" = arm64 ] || cp "$src/.cache/vulkan/licenses/"*.txt "$stage/licenses/"
cp "$src/third_party/monocypher/LICENCE.md" "$stage/licenses/monocypher-LICENSE.txt"
cp "$src/third_party/puff/LICENSE" "$stage/licenses/zlib-LICENSE.txt"
cp "$src/packaging/windows/MODEL-LICENSE.txt" "$stage/licenses/zenz-model-LICENSE.txt"
cp "$src/README.md" "$src/windows/aster.ico" "$stage/"
cp -r "$src/docs" "$stage/"

iscc=$(command -v iscc || true)
if [ -z "$iscc" ]; then
    iscc="/c/Program Files (x86)/Inno Setup 6/ISCC.exe"
fi
echo "Packing..."
# "-" options: Git Bash rewrites arguments starting with "/" into paths.
"$iscc" -Q "-DAppVersion=$version" "-DArch=$arch" "-DSourceDir=$(cygpath -w "$stage")" \
    "-DOutputDir=$(cygpath -w "$outdir")" "$(cygpath -w "$src/packaging/windows/aster.iss")"
ls -la "$outdir"
