# Builds Aster with Ninja in the Visual Studio developer shell:
#
#   build.ps1 -Arch x64 -BuildDir build      everything, with llama.cpp
#   build.ps1 -Arch x86 -BuildDir build32    only the text service
#
# The first needs what get-vulkan.sh fetches (run it before).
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
if ($Arch -eq 'x64') {
    # llama.cpp with Vulkan, without the Vulkan SDK.
    $vulkan = "$PWD\.cache\vulkan"
    if (-not (Test-Path "$vulkan\stamp")) { throw 'Run packaging/windows/get-vulkan.sh first.' }
    New-Item -ItemType Directory -Force $BuildDir | Out-Null
    $library = "$(Resolve-Path $BuildDir)\vulkan-1.lib"
    lib /nologo /machine:x64 "/def:$PSScriptRoot\vulkan-1.def" "/out:$library"
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    # (Keeps the compiled shaders, as ccache does the objects.)
    cl /nologo /std:c++20 /O2 /EHsc /W4 "$PSScriptRoot\glslc-cached.cpp" "/Fo$(Resolve-Path $BuildDir)\" `
        "/Fe$vulkan\bin\glslc-cached.exe" /link bcrypt.lib
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    $vulkan = $vulkan.Replace('\', '/')
    $options += '-DASTER_VULKAN=ON', "-DVulkan_INCLUDE_DIR=$vulkan/include",
        "-DVulkan_LIBRARY=$($library.Replace('\', '/'))",
        "-DVulkan_GLSLC_EXECUTABLE=$vulkan/bin/glslc-cached.exe", "-DSPIRV-Headers_DIR=$vulkan/cmake"
}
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
