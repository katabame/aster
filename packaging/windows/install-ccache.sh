#!/bin/bash
# Puts a pinned ccache on the PATH of the later steps of a GitHub Actions job
# (Windows, Git Bash).
set -euo pipefail

version=4.14.4
sha256=e3084bd3660319dd27d561edb95e33a926b11ca1617985ea50ed8a2ec24fe80e

dir="$RUNNER_TEMP/ccache"
curl -fsSL --retry 3 -o "$RUNNER_TEMP/ccache.zip" \
    "https://github.com/ccache/ccache/releases/download/v$version/ccache-$version-windows-x86_64.zip"
echo "$sha256  $RUNNER_TEMP/ccache.zip" | sha256sum -c
mkdir -p "$dir"
# Windows' own tar reads zip files (Git's does not; there is no unzip).
"$SYSTEMROOT/System32/tar.exe" -xf "$RUNNER_TEMP/ccache.zip" -C "$dir" --strip-components=1
"$dir/ccache.exe" --version | head -1
cygpath -w "$dir" >> "$GITHUB_PATH"
