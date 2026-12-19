#!/bin/bash
# Fetches what the Vulkan backend of llama.cpp is built with (Windows, Git
# Bash; it also runs on Linux) into .cache/vulkan, where build.ps1 looks:
#
#   include/             the headers of Vulkan and SPIR-V
#   cmake/               tells CMake that the SPIR-V headers are there
#   bin/glslc.exe        the shader compiler (needs only Windows' own DLLs)
#   licenses/
#
# Everything is pinned. Nothing of it is installed, and only the headers end
# up in what we ship.
set -euo pipefail

sdk=1.4.350.0
shaderc=2026.4-1
vulkan_sha256=70270d10bf2c1e074a06ee37a50b75d332993d1b80a1d9526eeed2da6d82ed22
spirv_sha256=9905d9341f20388adb852c77dd982f2c4d539fd68e6c1f1bcebf034715f2d1d5
shaderc_sha256=a4ad271f76acd2307ed67738770b30d6486bd3c7acff63ba83dd13e56ce9ab82

root=$(cd "$(dirname "$0")/../.." && pwd)
out=$root/.cache/vulkan
# What is there is good if it was made by this very script.
stamp=$(sha256sum < "$0" | cut -d' ' -f1)
if [ "$(cat "$out/stamp" 2>/dev/null)" = "$stamp" ]; then
    echo "Vulkan $sdk is already in $out"
    exit 0
fi

mkdir -p "$root/.cache"
work=$(mktemp -d "$root/.cache/vulkan.XXXXXX")
trap 'rm -rf "$work"' EXIT

fetch() { # <name> <sha256> <url>: unpacks into $work/<name>
    curl -fsSL --retry 3 -o "$work/$1.archive" "$3"
    echo "$2  $work/$1.archive" | sha256sum -c
    mkdir "$work/$1"
    # (CMake reads .zst everywhere; Git's tar does not.)
    (cd "$work/$1" && cmake -E tar xf "../$1.archive")
}
github=https://github.com/KhronosGroup
fetch vulkan "$vulkan_sha256" "$github/Vulkan-Headers/archive/refs/tags/vulkan-sdk-$sdk.tar.gz"
fetch spirv "$spirv_sha256" "$github/SPIRV-Headers/archive/refs/tags/vulkan-sdk-$sdk.tar.gz"
fetch shaderc "$shaderc_sha256" \
    "https://mirror.msys2.org/mingw/ucrt64/mingw-w64-ucrt-x86_64-shaderc-$shaderc-any.pkg.tar.zst"

new=$work/new
mkdir -p "$new/bin" "$new/cmake" "$new/licenses"
cp -R "$work/vulkan/Vulkan-Headers-vulkan-sdk-$sdk/include" "$new/include"
cp -R "$work/spirv/SPIRV-Headers-vulkan-sdk-$sdk/include/spirv" "$new/include/"
cp "$work/shaderc/ucrt64/bin/glslc.exe" "$new/bin/"
cp "$work/vulkan/Vulkan-Headers-vulkan-sdk-$sdk/LICENSE.md" "$new/licenses/Vulkan-Headers-LICENSE.txt"
cp "$work/spirv/SPIRV-Headers-vulkan-sdk-$sdk/LICENSE" "$new/licenses/SPIRV-Headers-LICENSE.txt"
# llama.cpp only asks whether the package exists: it finds the headers beside
# those of Vulkan.
echo '# The headers are in ../include.' > "$new/cmake/SPIRV-HeadersConfig.cmake"
echo "$stamp" > "$new/stamp"

rm -rf "$out"
mv "$new" "$out"
echo "Vulkan $sdk is in $out"
