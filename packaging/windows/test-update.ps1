# Updates an installation of Aster that is in use, as release.yml does:
#
#   test-update.ps1 -Old <released setup.exe> -New <setup.exe> -Stage <staged files>
#
# The update must not need a restart and must put the new files in place. Then the
# settings window updates it, too, with a server that stands in for GitHub (needs Python).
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

function CheckFiles {
    $files = @('aster.dll', 'x86\aster.dll', 'aster-server.exe', 'aster-settings.exe') +
        (Get-ChildItem "$Stage\data" -File | ForEach-Object { "data\$($_.Name)" })
    foreach ($name in $files) {
        if ((Get-FileHash "$app\$name").Hash -ne (Get-FileHash "$Stage\$name").Hash) {
            throw "$name is not the new one"
        }
    }
}

# Presses the button that updates Aster in its settings window. The installer is $New, by the
# name of a version to come: what happens is what will happen with the next release, except
# that Windows asks nobody here for the rights of an administrator.
function UpdateFromSettings {
    $version = '99.0.0'
    $name = (Split-Path $New -Leaf) -replace '^aster-[0-9.]+-', "aster-$version-"
    New-Item -ItemType Directory -Force "$work\site\v$version" | Out-Null
    Copy-Item $New "$work\site\v$version\$name"
    $asset = @{ name = $name; state = 'uploaded'; size = (Get-Item $New).Length
                digest = 'sha256:' + (Get-FileHash $New).Hash.ToLower() }
    $release = @{ tag_name = "v$version"; published_at = '2026-12-26T00:00:00Z'
                  body = "## 試験`n`n- **あ**"; assets = @($asset) }
    # (An array of one; Python answers /releases?per_page=30 with the file of this name.)
    [IO.File]::WriteAllText("$work\site\releases", (ConvertTo-Json @($release) -Depth 5))
    $port = 8437
    $server = Start-Process python -PassThru -WindowStyle Hidden -ArgumentList '-m', 'http.server',
        "$port", '--bind', '127.0.0.1', '--directory', "`"$work\site`""
    Add-Type -Namespace W -Name U -MemberDefinition @'
[DllImport("user32", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowExW(IntPtr parent, IntPtr after, string type, string name);
[DllImport("user32")] public static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
[DllImport("user32")] public static extern int GetDlgCtrlID(IntPtr control);
[DllImport("user32")] public static extern bool PostMessageW(IntPtr window, uint message, IntPtr w, IntPtr l);
'@
    # The settings window of a process, and its button with this text.
    function Window([int] $process) {
        $window = [IntPtr]::Zero
        while (($window = [W.U]::FindWindowExW([IntPtr]::Zero, $window, 'AsterSettings', [NullString]::Value)) -ne [IntPtr]::Zero) {
            $owner = [uint32] 0
            [void] [W.U]::GetWindowThreadProcessId($window, [ref] $owner)
            if ($owner -eq $process) { return $window }
        }
        return [IntPtr]::Zero
    }
    function Button([int] $process, [string] $text) {
        $window = Window $process
        if ($window -eq [IntPtr]::Zero) { return $window }
        return [W.U]::FindWindowExW($window, [IntPtr]::Zero, 'Button', $text)
    }
    function WaitUntil([string] $what, [int] $seconds, [scriptblock] $done) {
        for ($i = 0; -not (& $done); ++$i) {
            if ($i -ge $seconds * 10) { throw "from the settings window: $what" }
            Start-Sleep -Milliseconds 100
        }
    }
    try {
        WaitUntil 'the server does not answer' 30 {
            try { [void] (Invoke-WebRequest "http://127.0.0.1:$port/releases" -UseBasicParsing); $true } catch { $false }
        }
        $settings = Start-Process "$app\aster-settings.exe" -PassThru -ArgumentList '--updates', "http://127.0.0.1:$port"
        $label = "$version に更新する(&U)"
        WaitUntil 'there is no new version' 60 { (Button $settings.Id $label) -ne [IntPtr]::Zero }
        # (WM_COMMAND, as the button sends it. A click would need the window to be in front.)
        $button = Button $settings.Id $label
        if (-not [W.U]::PostMessageW((Window $settings.Id), 0x111, [IntPtr] [W.U]::GetDlgCtrlID($button), $button)) {
            throw 'the button cannot be pressed'
        }
        WaitUntil 'it does not end' 300 { $settings.HasExited }
        WaitUntil 'the new one does not open' 60 {
            $script:next = Get-Process aster-settings -ErrorAction SilentlyContinue | Where-Object Id -ne $settings.Id
            $script:next -and (Window $script:next.Id) -ne [IntPtr]::Zero
        }
        if ($script:next.Path -ne "$app\aster-settings.exe") { throw "another one opened: $($script:next.Path)" }
        # (It was open: its file was moved aside.)
        if (-not (Test-Path "$app\aster-settings.exe.*.old")) { throw 'the installer has not run' }
        if (Test-Path "$env:LOCALAPPDATA\Aster\update") { throw 'the installer was left behind' }
        CheckFiles
        CheckServer
    } finally {
        Get-Content "$env:LOCALAPPDATA\Aster\settings.log" -ErrorAction SilentlyContinue | Write-Host
        Get-Process aster-settings -ErrorAction SilentlyContinue | Stop-Process -Force
        $server | Stop-Process -Force -ErrorAction SilentlyContinue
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
    CheckFiles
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

    UpdateFromSettings
    foreach ($h in $holders) { if ($h.HasExited) { throw 'a holder has exited' } }

    # Once nothing uses them, the next update removes the files moved aside.
    $holders | Stop-Process -Force
    $holders | Wait-Process
    $holders = @()
    Install $New 'again'
    if ($left = OldFiles) {
        tasklist /m aster.dll | Write-Host
        throw "left behind: $($left.Name)"
    }
    Write-Host 'The update works without a restart, and from the settings window.'
} finally {
    $holders | Stop-Process -Force -ErrorAction SilentlyContinue
}
