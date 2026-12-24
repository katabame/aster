# Builds Aster with Ninja in the Visual Studio developer shell:
#
#   build.ps1 -Arch x64 -BuildDir build      everything, with llama.cpp
#   build.ps1 -Arch arm64 -BuildDir build-arm64   the same, on Windows on ARM
#   build.ps1 -Arch x86 -BuildDir build32    only the text service
#
# The first needs what get-vulkan.sh fetches (run it before).
#
# On ARM the text service holds the code for ARM and for x64 applications, so
# it is built twice more (windows/arm64x.cmake) and put in the place of the one
# for ARM alone. aster-tip-test-x64.exe tests it as an x64 application.
#
# -NoTests: only what the installer has in it.
#
# CI and build-installer.sh both build with it, with the same directories:
# what ccache kept of one is then good for the other (it goes by the command
# line, paths included). Without ccache it builds all the same.
param(
    [Parameter(Mandatory)] [ValidateSet('x64', 'arm64', 'x86')] [string] $Arch,
    [Parameter(Mandatory)] [string] $BuildDir,
    [string] $Version = '',
    [switch] $NoTests
)
$ErrorActionPreference = 'Stop'
Set-Location (Resolve-Path "$PSScriptRoot\..\..")

$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath
$hostArch = if ([Runtime.InteropServices.RuntimeInformation]::OSArchitecture -eq 'Arm64') { 'arm64' } else { 'x64' }
Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments "-arch=$Arch -host_arch=$hostArch"

# (No C++ modules here: without scanning for them, which also takes options
# that ccache does not cache.)
$options = @('-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_CXX_SCAN_FOR_MODULES=OFF')
$options += if ($Arch -eq 'x86') { '-DASTER_TIP_ONLY=ON' } else { '-DASTER_BUNDLED_LLAMA=ON' }
if ($Arch -eq 'arm64') {
    # llama.cpp does not take Visual C++ for ARM.
    $options += '-DCMAKE_C_COMPILER=clang-cl', '-DCMAKE_CXX_COMPILER=clang-cl',
        '-DCMAKE_C_COMPILER_TARGET=arm64-pc-windows-msvc', '-DCMAKE_CXX_COMPILER_TARGET=arm64-pc-windows-msvc',
        "-DCMAKE_PROJECT_INCLUDE=$("$PSScriptRoot\showincludes.cmake".Replace('\', '/'))"
}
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
    # What ccache did, to show why it could not cache a call.
    New-Item -ItemType Directory -Force $BuildDir | Out-Null
    $env:CCACHE_LOGFILE = "$(Resolve-Path $BuildDir)\ccache.log"
    Remove-Item -Force -ErrorAction SilentlyContinue $env:CCACHE_LOGFILE
}
function ShowCcache {
    if (-not $ccache) { return }
    ccache --show-stats -v
    if (Test-Path $env:CCACHE_LOGFILE) {
        Select-String -Path $env:CCACHE_LOGFILE -Pattern 'unsupported|not supported' |
            ForEach-Object { $_.Line -replace '^\[[^\]]*\] *', '' } | Sort-Object -Unique |
            Select-Object -First 20
        Remove-Item -Force $env:CCACHE_LOGFILE
    }
}
cmake -S . -B $BuildDir @options
if ($LASTEXITCODE) { exit $LASTEXITCODE }
$targets = @()
if ($NoTests) {
    $targets = switch ($Arch) {
        'x64' { 'aster-tip', 'aster-server', 'aster-settings' }
        'arm64' { 'aster-server', 'aster-settings' } # (the text service: below)
        'x86' { 'aster-tip' }
    }
    $targets = @('--target') + $targets
}
cmake --build $BuildDir @targets
if ($LASTEXITCODE) { exit $LASTEXITCODE }
ShowCcache

if ($Arch -eq 'arm64') {
    # (With the generator of Visual Studio, which knows where the libraries of
    # each are.) MSBuild takes no compiler launcher: it runs a copy of ccache
    # named cl.exe, which finds the real cl.exe of each platform on the PATH
    # MSBuild sets (ccache's manual, "MSVC"). One compiler call per file, and
    # no file tracking, which does not follow ccache.
    $vsGlobals = @()
    if ($ccache) {
        $masquerade = "$(Resolve-Path $BuildDir)\ccache-cl"
        New-Item -ItemType Directory -Force $masquerade | Out-Null
        Copy-Item -Force $ccache.Source "$masquerade\cl.exe"
        $vsGlobals = @("-DCMAKE_VS_GLOBALS=CLToolExe=cl.exe;CLToolPath=$masquerade;TrackFileAccess=false;UseMultiToolTask=true")
        ccache --zero-stats
    }
    $inputs = "$(Resolve-Path $BuildDir)\arm64-inputs.rsp"
    function BuildTip([string] $platform, [string] $target, [string[]] $more) {
        $dir = "$BuildDir\tip-$platform"
        $common = @('-DASTER_TIP_ONLY=ON', '-DCMAKE_CXX_SCAN_FOR_MODULES=OFF') + $vsGlobals + $more
        if ($Version) { $common += "-DASTER_VERSION=$Version" }
        cmake -S . -B $dir -A $platform @common | Out-Host
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
        cmake --build $dir --config Release --target $target --parallel | Out-Host
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
        "$dir\Release"
    }
    $argument = "-DASTER_ARM64X_INPUTS=$($inputs.Replace('\', '/'))"
    BuildTip 'ARM64' 'aster-tip' '-DASTER_ARM64X=ARM64', $argument | Out-Null
    $both = BuildTip 'ARM64EC' 'aster-tip' '-DASTER_ARM64X=ARM64EC', $argument
    Copy-Item -Force "$both\aster.dll" "$BuildDir\aster.dll"
    if (-not (dumpbin /nologo /headers "$BuildDir\aster.dll" | Select-String 'ARM64X')) {
        throw 'aster.dll is not for both ARM and x64 applications'
    }
    if (-not $NoTests) {
        $x64 = BuildTip 'x64' 'aster-tip-test' @()
        Copy-Item -Force "$x64\aster-tip-test.exe" "$BuildDir\aster-tip-test-x64.exe"
    }
    ShowCcache
}
exit 0
