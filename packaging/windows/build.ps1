# Builds Aster with Ninja in the Visual Studio developer shell:
#
#   build.ps1 -Arch x64 -BuildDir build      everything, with llama.cpp
#   build.ps1 -Arch x86 -BuildDir build32    only the text service
#
# CI and build-installer.sh both build with it, with the same directories:
# what ccache kept of one is then good for the other (it goes by the command
# line, paths included). Without ccache it builds all the same.
param(
    [Parameter(Mandatory)] [ValidateSet('x64', 'x86')] [string] $Arch,
    [Parameter(Mandatory)] [string] $BuildDir,
    [string] $Version = ''
)
$ErrorActionPreference = 'Stop'
Set-Location (Resolve-Path "$PSScriptRoot\..\..")

$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath
Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments "-arch=$Arch -host_arch=x64"

$options = @('-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release')
$options += if ($Arch -eq 'x64') { '-DASTER_BUNDLED_LLAMA=ON' } else { '-DASTER_TIP_ONLY=ON' }
if ($Version) { $options += "-DASTER_VERSION=$Version" }
$ccache = Get-Command ccache -ErrorAction SilentlyContinue
if ($ccache) {
    $options += '-DCMAKE_C_COMPILER_LAUNCHER=ccache', '-DCMAKE_CXX_COMPILER_LAUNCHER=ccache'
    ccache --zero-stats
}
cmake -S . -B $BuildDir @options
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build $BuildDir
if ($LASTEXITCODE) { exit $LASTEXITCODE }
if ($ccache) { ccache --show-stats }
exit 0
