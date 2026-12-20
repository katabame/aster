# Updates an installation of Aster that is in use, as release.yml does:
#
#   test-update.ps1 -Old <released setup.exe> -New <setup.exe> -Stage <staged files>
#
# The update must not need a restart and must put the new files in place.
# It installs Aster for real: run it on a machine to throw away.
param(
    [Parameter(Mandatory)] [string] $Old,
    [Parameter(Mandatory)] [string] $New,
    [Parameter(Mandatory)] [string] $Stage
)
$ErrorActionPreference = 'Stop'
$app = "$env:ProgramFiles\Aster"
$work = Join-Path ([IO.Path]::GetTempPath()) "aster-update-$PID"
New-Item -ItemType Directory -Force $work | Out-Null

# (Not -Wait: that would wait for the server it starts, too.)
function Install([string] $setup, [string] $name) {
    $log = "$work\$name.log"
    $p = Start-Process $setup -PassThru -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES',
        '/NORESTART', '/RESTARTEXITCODE=3010', "/LOG=`"$log`""
    $null = $p.Handle # or there is no exit code
    if (-not $p.WaitForExit(600000)) { $p.Kill(); throw "${name}: the installer hangs" }
    Write-Host "${name}: exit code $($p.ExitCode)"
    Select-String -Path $log -Pattern 'aside|restart|in use' |
        ForEach-Object { Write-Host "  $($_.Line)" }
    if ($p.ExitCode -ne 0) {
        Get-Content $log -Tail 60 | Write-Host
        throw "${name}: exit code $($p.ExitCode) (3010: needs a restart)"
    }
}

function OldFiles { @(Get-ChildItem $app -Recurse -Filter *.old) }

# An application with Aster in it: the DLL loaded, a data file mapped with its
# handle closed (as Dictionary::load does), and the server started whenever it
# is not running.
$holder = @'
param($Dll, $Data, $Server, $Ready)
$ErrorActionPreference = 'Stop'
Add-Type -Namespace W -Name K -MemberDefinition '[DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] public static extern IntPtr LoadLibraryW(string path);'
if ([W.K]::LoadLibraryW($Dll) -eq [IntPtr]::Zero) { throw "cannot load $Dll" }
$file = [IO.File]::Open($Data, 'Open', 'Read', 'Read')
$map = [IO.MemoryMappedFiles.MemoryMappedFile]::CreateFromFile($file, [NullString]::Value, 0, 'Read', $null, 'None', $true)
$view = $map.CreateViewAccessor(0, 0, 'Read')
$file.Dispose()
Set-Content $Ready 'ready'
while ($true) {
    if (-not (Get-Process aster-server -ErrorAction SilentlyContinue)) {
        try { Start-Process $Server } catch { }
    }
    Start-Sleep -Milliseconds 50
}
'@
Set-Content "$work\holder.ps1" $holder

# Two of them, of 64 and 32 bits.
function StartHolders {
    foreach ($bits in @(@('System32', 'aster.dll'), @('SysWOW64', 'x86\aster.dll'))) {
        $ready = "$work\$([Guid]::NewGuid()).ready"
        Start-Process "$env:windir\$($bits[0])\WindowsPowerShell\v1.0\powershell.exe" `
            -PassThru -NoNewWindow -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass',
            '-File', "`"$work\holder.ps1`"", "`"$app\$($bits[1])`"", "`"$app\data\mozc-extras.tsv`"",
            "`"$app\aster-server.exe`"", "`"$ready`""
        for ($i = 0; -not (Test-Path $ready); ++$i) {
            if ($i -ge 300) { throw "the holder of $($bits[1]) did not start" }
            Start-Sleep -Milliseconds 100
        }
    }
}

# The server running now is the new one: the old file can be deleted.
function CheckServer {
    Start-Sleep -Seconds 2
    if (-not (Get-Process aster-server -ErrorAction SilentlyContinue)) { throw 'no server is running' }
    Get-ChildItem $app -Filter 'aster-server.exe.*.old' | Remove-Item -Force
}

$holders = @()
try {
    Install $Old 'old'
    $holders += StartHolders

    Install $New 'update'
    foreach ($h in $holders) { if ($h.HasExited) { throw 'a holder has exited' } }
    $files = @('aster.dll', 'x86\aster.dll', 'aster-server.exe', 'aster-settings.exe') +
        (Get-ChildItem "$Stage\data" -File | ForEach-Object { "data\$($_.Name)" })
    foreach ($name in $files) {
        if ((Get-FileHash "$app\$name").Hash -ne (Get-FileHash "$Stage\$name").Hash) {
            throw "$name is not the new one"
        }
    }
    $names = OldFiles | ForEach-Object { $_.Name }
    Write-Host "moved aside: $names"
    if (@($names -like 'aster.dll.*').Count -ne 2) { throw 'the DLLs were not in use: nothing was tested' }
    CheckServer

    # Another update, with applications that have the files moved aside and
    # others, started since, that have the ones in place.
    $holders += StartHolders
    Install $New 'second'
    if (@(OldFiles | Where-Object Name -like 'aster.dll.*').Count -ne 4) {
        throw 'the second update did not move the DLLs aside'
    }
    CheckServer

    # Once nothing uses them, the next update removes the files moved aside.
    $holders | Stop-Process -Force
    $holders | Wait-Process
    $holders = @()
    Install $New 'again'
    if ($left = OldFiles) {
        tasklist /m aster.dll | Write-Host
        throw "left behind: $($left.Name)"
    }
    Write-Host 'The update works without a restart.'
} finally {
    $holders | Stop-Process -Force -ErrorAction SilentlyContinue
}
