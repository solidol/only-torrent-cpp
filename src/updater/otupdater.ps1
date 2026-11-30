# Standalone release check, installation transaction, and rollback.
param([string]$InstallRoot = $PSScriptRoot, [switch]$SelfTest)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem

function Save-Journal($Root, $State) {
    $journal = Join-Path $Root '.ot-update\journal.json'
    $temporary = "$journal.tmp"
    $stream = [IO.File]::Open($temporary, 'Create', 'Write', 'None')
    try {
        $data = [Text.Encoding]::UTF8.GetBytes(($State | ConvertTo-Json -Depth 8))
        $stream.Write($data, 0, $data.Length)
        $stream.Flush($true)
    } finally { $stream.Dispose() }
    if ([IO.File]::Exists($journal)) { [IO.File]::Replace($temporary, $journal, [NullString]::Value) }
    else { [IO.File]::Move($temporary, $journal) }
}

function Get-Target([string]$Root, [string]$Name) {
    $parts = $Name -split '[/\\]'
    if ($parts.Count -gt 12 -or $parts[0] -match '^(\.ot-|profile$|tasks$|resume$|torrents$|settings\.json$|profile\.lock$)') {
        throw 'Invalid package path.'
    }
    $path = $Root
    foreach ($part in $parts) {
        if (!$part -or $part -match '[\x00-\x1f:<>"|?*]|[ .]$|^(CON|PRN|AUX|NUL|COM[0-9]|LPT[0-9])(\.|$)') {
            throw 'Invalid package path.'
        }
        $path = Join-Path $path $part
        $item = Get-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
        if ($item -and ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Linked paths are unsupported.' }
    }
    if ($env:OT_PROFILE_DIR) {
        $profile = [IO.Path]::GetFullPath($env:OT_PROFILE_DIR).TrimEnd('\')
        if ($path.Equals($profile, [StringComparison]::OrdinalIgnoreCase) -or
            $path.StartsWith($profile + '\', [StringComparison]::OrdinalIgnoreCase)) {
            throw 'Package overlaps the torrent profile.'
        }
    }
    return $path
}

function Copy-Atomic($Source, $Destination, $Scratch) {
    # Scratch and the installation live on the same volume.
    [IO.File]::Copy($Source, $Scratch, $true)
    $stream = [IO.File]::Open($Scratch, 'Open', 'Write', 'None')
    try { $stream.Flush($true) } finally { $stream.Dispose() }
    if ([IO.File]::Exists($Destination)) { [IO.File]::Replace($Scratch, $Destination, [NullString]::Value) }
    else { [IO.File]::Move($Scratch, $Destination) }
}

function Clear-Transaction($Root) {
    $work = Join-Path $Root '.ot-update'
    if (Test-Path -LiteralPath $work) {
        if ((Get-Item -LiteralPath $work -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Invalid update workspace.' }
        $resolved = (Resolve-Path -LiteralPath $work).ProviderPath
        $expected = [IO.Path]::GetFullPath((Join-Path $Root '.ot-update'))
        if ($resolved -ne $expected) { throw 'Invalid update workspace.' }
        Remove-Item -LiteralPath $resolved -Force -Recurse
    }
}

function Restore-Transaction($Root) {
    $work = Join-Path $Root '.ot-update'
    $journal = Join-Path $work 'journal.json'
    if (Test-Path -LiteralPath $work) {
        if ((Get-Item -LiteralPath $work -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Invalid update workspace.' }
    }
    if (Test-Path -LiteralPath $journal) {
        $state = Get-Content -Raw -Encoding UTF8 -LiteralPath $journal | ConvertFrom-Json
        if ($state.phase -ne 'committed') {
            foreach ($file in $state.files) {
                $target = Get-Target $Root $file.name
                if ($file.existed) { Copy-Atomic (Join-Path "$work\backup" $file.name) $target "$work\replace.tmp" }
                elseif ([IO.File]::Exists($target)) { [IO.File]::Delete($target) }
            }
            foreach ($name in @($state.directories | Sort-Object Length -Descending)) {
                $target = Get-Target $Root $name
                if ([IO.Directory]::Exists($target) -and !@(Get-ChildItem -LiteralPath $target -Force).Count) {
                    [IO.Directory]::Delete($target)
                }
            }
        }
    }
    Clear-Transaction $Root
}

function Install-Staged($Root, $Stage, [int]$FailAfter = 0) {
    $work = Join-Path $Root '.ot-update'
    [IO.Directory]::CreateDirectory("$work\backup") | Out-Null
    $files = @()
    $directories = @()
    foreach ($file in Get-ChildItem -LiteralPath $Stage -Recurse -File) {
        $name = $file.FullName.Substring($Stage.Length + 1)
        $target = Get-Target $Root $name
        $directory = Split-Path $name -Parent
        while ($directory -and ![IO.Directory]::Exists((Get-Target $Root $directory))) {
            if ($directory -notin $directories) { $directories += $directory }
            $directory = Split-Path $directory -Parent
        }
        $existing = [IO.File]::Exists($target)
        if ($existing) {
            $backup = Join-Path "$work\backup" $name
            [IO.Directory]::CreateDirectory((Split-Path $backup -Parent)) | Out-Null
            [IO.File]::Copy($target, $backup)
            $stream = [IO.File]::Open($backup, 'Open', 'Write', 'None')
            try { $stream.Flush($true) } finally { $stream.Dispose() }
        }
        $files += @{name=$name; existed=$existing}
    }
    $state = @{phase='pending'; files=$files; directories=$directories}
    Save-Journal $Root $state
    $count = 0
    foreach ($file in $files) {
        $target = Get-Target $Root $file.name
        [IO.Directory]::CreateDirectory((Split-Path $target -Parent)) | Out-Null
        Copy-Atomic (Join-Path $Stage $file.name) $target "$work\replace.tmp"
        if ($FailAfter -gt 0 -and ++$count -eq $FailAfter) { throw 'Injected copy failure.' }
    }
    return $state
}

function Expand-Package($Zip, $Stage) {
    [IO.Directory]::CreateDirectory($Stage) | Out-Null
    $archive = [IO.Compression.ZipFile]::OpenRead($Zip)
    try {
        $total = 0L
        $names = @{}
        if ($archive.Entries.Count -gt 256) { throw 'Too many package entries.' }
        foreach ($entry in $archive.Entries) {
            if ($entry.FullName.EndsWith('/')) { continue }
            $target = Get-Target $Stage $entry.FullName
            $total += $entry.Length
            if ($total -gt 512MB -or $entry.Length -gt 128MB -or $names.ContainsKey($target)) { throw 'Invalid package entries.' }
            $names[$target] = $true
            [IO.Directory]::CreateDirectory((Split-Path $target -Parent)) | Out-Null
            $inputStream = $entry.Open()
            $outputStream = [IO.File]::Create($target)
            try {
                $buffer = New-Object byte[] 65536
                $length = 0L
                while (($count = $inputStream.Read($buffer, 0, $buffer.Length)) -gt 0) {
                    $length += $count
                    if ($length -gt $entry.Length) { throw 'Invalid expanded length.' }
                    $outputStream.Write($buffer, 0, $count)
                }
                if ($length -ne $entry.Length) { throw 'Incomplete package entry.' }
            } finally { $outputStream.Dispose(); $inputStream.Dispose() }
        }
    } finally { $archive.Dispose() }
}

function Download($Url, $Path, $Limit, [switch]$Asset) {
    $uri = [Uri]$Url
    for ($redirect = 0; $redirect -le 5; ++$redirect) {
        if ($uri.Scheme -ne 'https') { throw 'An HTTPS endpoint was required.' }
        $request = [Net.HttpWebRequest]::Create($uri)
        $request.AllowAutoRedirect = $false
        $request.UserAgent = 'Only-Torrent-Updater'
        if ($uri.Host -eq 'api.github.com' -and $uri.IsDefaultPort) {
            $request.Accept = if ($Asset) { 'application/octet-stream' } else { 'application/vnd.github+json' }
            if ($env:OT_GITHUB_TOKEN) { $request.Headers['Authorization'] = 'Bearer ' + $env:OT_GITHUB_TOKEN }
        }
        $request.Timeout = 20000
        $request.ReadWriteTimeout = 20000
        $response = $request.GetResponse()
        try {
            if ([int]$response.StatusCode -in 301,302,303,307,308) {
                $uri = [Uri]::new($uri, $response.Headers['Location'])
                continue
            }
            if ([int]$response.StatusCode -ne 200 -or $response.ContentLength -gt $Limit) { throw 'Invalid download response.' }
            $network = $response.GetResponseStream()
            $output = [IO.File]::Create($Path)
            try {
                $bytes = New-Object byte[] 65536
                $total = 0L
                $timer = [Diagnostics.Stopwatch]::StartNew()
                while (($n = $network.Read($bytes, 0, $bytes.Length)) -gt 0) {
                    $total += $n
                    if ($total -gt $Limit -or $timer.Elapsed.TotalMinutes -gt 5) { throw 'Download limit reached.' }
                    $output.Write($bytes, 0, $n)
                }
            } finally { $output.Dispose(); $network.Dispose() }
            return
        } finally { $response.Dispose() }
    }
    throw 'Too many download redirects.'
}

function Stop-Client($Root) {
    $exe = Join-Path $Root 'otorrent.exe'
    foreach ($process in Get-Process -Name otorrent -ErrorAction SilentlyContinue) {
        if ($process.Path -ne $exe) { continue }
        if (![NativeUpdate]::CloseClient($process.Id) -or !$process.WaitForExit(45000)) { throw 'Close Only Torrent and retry.' }
    }
}

function Start-Client($Root, [switch]$Updated) {
    $exe = Join-Path $Root 'otorrent.exe'
    if (!(Test-Path -LiteralPath $exe -PathType Leaf)) { throw 'The updated client executable is missing.' }
    $arguments = if ($Updated) { '--updated' } else { '' }
    $identity = [Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
    if ($identity.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        # Delegate to the interactive Explorer so the torrent client does not inherit elevation.
        $desktopHandle = 0
        $shell = New-Object -ComObject Shell.Application
        $shell.Windows().FindWindowSW(0, 0, 8, [ref]$desktopHandle, 1).Document.Application.ShellExecute($exe, $arguments, $Root, 'open', 1)
    } else {
        $start = New-Object Diagnostics.ProcessStartInfo($exe, $arguments)
        $start.WorkingDirectory = $Root
        [Diagnostics.Process]::Start($start) | Out-Null
    }
    $limit = [DateTime]::UtcNow.AddSeconds(15)
    do {
        foreach ($client in Get-Process -Name otorrent -ErrorAction SilentlyContinue) {
            if ($client.Path -eq $exe -and $client.MainWindowHandle -ne 0 -and
                [NativeUpdate]::GetClass($client.MainWindowHandle) -eq 'OnlyTorrentCppMain') {
                [NativeUpdate]::Activate($client.MainWindowHandle)
                return
            }
        }
        Start-Sleep -Milliseconds 150
    } while ([DateTime]::UtcNow -lt $limit)
    throw 'The client did not open its main window.'
}

function Remove-PrivateTemp($Path) {
    if (!(Test-Path -LiteralPath $Path)) { return }
    $resolved = (Resolve-Path -LiteralPath $Path).ProviderPath
    $parent = (Resolve-Path -LiteralPath ([IO.Path]::GetTempPath())).ProviderPath.TrimEnd('\')
    if ((Split-Path $resolved -Parent).TrimEnd('\') -ne $parent -or
        (Split-Path $resolved -Leaf) -notmatch '^ot-updater-(test-)?[0-9a-f-]{36}$') {
        throw 'Unexpected temporary path.'
    }
    Remove-Item -LiteralPath $resolved -Force -Recurse
}

if ($SelfTest) {
    $root = Join-Path ([IO.Path]::GetTempPath()) ('ot-updater-test-' + [guid]::NewGuid())
    $stage = Join-Path $root 'stage'
    $target = Join-Path $root 'client'
    try {
        [IO.Directory]::CreateDirectory("$stage\nested") | Out-Null
        [IO.Directory]::CreateDirectory($target) | Out-Null
        Set-Content "$stage\client.bin" 'new'; Set-Content "$stage\nested\extra.bin" 'added'
        Set-Content "$target\client.bin" 'old'; Set-Content "$target\keep.bin" 'keep'
        try { Install-Staged $target $stage 2 | Out-Null; throw 'Missing injected failure' }
        catch { if ($_.Exception.Message -ne 'Injected copy failure.') { throw } }
        Restore-Transaction $target
        if ((Get-Content "$target\client.bin") -ne 'old' -or (Test-Path "$target\nested")) { throw 'Rollback failed' }
        $state = Install-Staged $target $stage
        if ((Get-Content "$target\client.bin") -ne 'new' -or !(Test-Path "$target\nested\extra.bin")) { throw 'Install failed' }
        Restore-Transaction $target
        if ((Get-Content "$target\client.bin") -ne 'old' -or (Test-Path "$target\nested")) { throw 'Interruption recovery failed' }
        $state = Install-Staged $target $stage
        try { Start-Client $target -Updated; throw 'Unexpected restart' }
        catch { if ($_.Exception.Message -ne 'The updated client executable is missing.') { throw } }
        Restore-Transaction $target
        if ((Get-Content "$target\client.bin") -ne 'old' -or (Test-Path "$target\nested")) { throw 'Restart rollback failed' }
        $state = Install-Staged $target $stage
        $state.phase = 'committed'
        Save-Journal $target $state
        Restore-Transaction $target
        if ((Get-Content "$target\client.bin") -ne 'new' -or !(Test-Path "$target\keep.bin") -or (Test-Path "$target\.ot-update")) { throw 'Commit failed' }
        try { Get-Target $target '../escape' | Out-Null; throw 'Traversal accepted' }
        catch { if ($_.Exception.Message -eq 'Traversal accepted') { throw } }
        Write-Output 'Updater transaction tests passed.'
        exit 0
    } finally {
        Remove-PrivateTemp $root
    }
}

Add-Type -AssemblyName System.Windows.Forms
Add-Type -TypeDefinition @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class NativeUpdate {
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr hwnd);
    [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr hwnd, int command);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr hwnd, StringBuilder name, int size);
    public static string GetClass(IntPtr hwnd) { var name = new StringBuilder(256); GetClassName(hwnd, name, name.Capacity); return name.ToString(); }
    delegate bool EnumCallback(IntPtr hwnd, IntPtr parameter);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumCallback callback, IntPtr parameter);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll")] static extern bool PostMessage(IntPtr hwnd, uint message, IntPtr wParam, IntPtr lParam);
    public static bool CloseClient(int processId) {
        bool posted = false;
        EnumWindows((window, ignored) => {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            if (owner != (uint)processId || GetClass(window) != "OnlyTorrentCppMain") return true;
            // WM_CLOSE with the update marker also works with older clients.
            posted = PostMessage(window, 0x10, new IntPtr(0x4F545550), IntPtr.Zero);
            return false;
        }, IntPtr.Zero);
        return posted;
    }
    public static void Activate(IntPtr hwnd) { ShowWindow(hwnd, 9); SetForegroundWindow(hwnd); }
}
"@
$InstallRoot = [IO.Path]::GetFullPath($InstallRoot).TrimEnd('\')
if (!(Test-Path -LiteralPath (Join-Path $InstallRoot 'otorrent.exe'))) { exit 1 }
$lockPath = Join-Path $InstallRoot '.ot-update.lock'
if ((Test-Path -LiteralPath $lockPath) -and ((Get-Item -LiteralPath $lockPath -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { exit 1 }
try { $lock = [IO.File]::Open($lockPath, 'OpenOrCreate', 'ReadWrite', 'None') }
catch { exit 1 }
$temp = Join-Path ([IO.Path]::GetTempPath()) ('ot-updater-' + [guid]::NewGuid())
[IO.Directory]::CreateDirectory($temp) | Out-Null
try {
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    $profile = if ($env:OT_PROFILE_DIR) { $env:OT_PROFILE_DIR } else { Join-Path $env:APPDATA 'Only Torrent Cpp' }
    $locale = 'uk-UA'
    try {
        $settings = Get-Content -Raw -Encoding UTF8 -LiteralPath (Join-Path $profile 'settings.json') | ConvertFrom-Json
        if ($settings.interfaceLanguage -eq 'en-US') { $locale = 'en-US' }
    } catch { }
    $catalog = Get-Content -Raw -Encoding UTF8 -LiteralPath (Join-Path $InstallRoot "Languages/$locale.json") | ConvertFrom-Json
    function T([string]$key) { $catalog."ui.updater.$key" }
    [Windows.Forms.Application]::EnableVisualStyles()
    $form = New-Object Windows.Forms.Form
    $form.Text = (T 'title')
    $form.StartPosition = 'CenterScreen'
    $form.ClientSize = [Drawing.Size]::new(530, 118)
    $form.FormBorderStyle = 'FixedDialog'
    $form.MaximizeBox = $false
    $form.MinimizeBox = $false
    $status = New-Object Windows.Forms.Label
    $status.SetBounds(12, 12, 506, 58)
    $button = New-Object Windows.Forms.Button
    $button.Text = (T 'button')
    $button.SetBounds(412, 75, 105, 31)
    $button.Enabled = $false
    $form.Controls.AddRange(@($status,$button))
    $script:offer = $null
    $script:busy = $false
    $repo = 'solidol/only-torrent-cpp'
    $form.Add_FormClosing({ param($sender,$event) if ($script:busy) { $event.Cancel = $true } })
    $form.Add_Shown({
        [NativeUpdate]::Activate($form.Handle)
        try {
            $work = Join-Path $InstallRoot '.ot-update'
            $journal = Join-Path $work 'journal.json'
            if (Test-Path -LiteralPath $journal) {
                $status.Text = (T 'recovering')
                $status.Refresh()
                Stop-Client $InstallRoot
                Restore-Transaction $InstallRoot
                Start-Client $InstallRoot
                $form.Close()
                return
            }
            Clear-Transaction $InstallRoot
            $status.Text = (T 'checking')
            $status.Refresh()
            Download "https://api.github.com/repos/$repo/releases/latest" "$temp\release.json" 2MB
            $release = Get-Content -Raw -Encoding UTF8 -LiteralPath "$temp\release.json" | ConvertFrom-Json
            if ($release.draft -or $release.prerelease -or $release.tag_name -notmatch '^v\d+\.\d+\.\d+\.\d+$') { throw 'Unsupported release.' }
            $next = $release.tag_name.Substring(1)
            $current = (Get-Item -LiteralPath (Join-Path $InstallRoot 'otorrent.exe')).VersionInfo.FileVersion
            if ([version]$next -le [version]$current) { $status.Text = (T 'current') -f $current; return }
            $asset = "Only-Torrent-$next-Win64.zip"
            $base = "https://github.com/$repo/releases/download/$($release.tag_name)/$asset"
            $assets = @()
            foreach ($url in @($base, "$base.sha256")) {
                $entry = @($release.assets | Where-Object { $_.browser_download_url -ceq $url })
                if ($entry.Count -ne 1 -or $entry[0].id -notmatch '^\d+$') { throw 'This release has no Windows update package.' }
                $assets += "https://api.github.com/repos/$repo/releases/assets/$($entry[0].id)"
            }
            $script:offer = @{version=$next; zip=$assets[0]; checksum=$assets[1]}
            $status.Text = (T 'available') -f $next, $current
            $button.Enabled = $true
        } catch { $status.Text = (T 'checkFailed') -f $_.Exception.Message }
    })
    $button.Add_Click({
        $script:busy = $true
        $button.Enabled = $false
        $closed = $false
        try {
            $status.Text = (T 'downloading')
            $status.Refresh()
            Download $script:offer.zip "$temp\package.zip" 128MB -Asset
            Download $script:offer.checksum "$temp\package.sha256" 4KB -Asset
            $checksum = (Get-Content -Raw "$temp\package.sha256").Trim()
            if ($checksum -notmatch '^([A-Fa-f0-9]{64})(\s|$)' -or
                (Get-FileHash "$temp\package.zip" -Algorithm SHA256).Hash -ne $Matches[1]) { throw 'The package checksum is invalid.' }
            $stage = Join-Path $temp 'files'
            Expand-Package "$temp\package.zip" $stage
            if ((Get-Item -LiteralPath "$stage\otorrent.exe").VersionInfo.FileVersion -ne $script:offer.version -or
                !(Test-Path -LiteralPath "$stage\otupdater.exe") -or !(Test-Path -LiteralPath "$stage\otupdater.ps1")) {
                throw 'The package does not match the advertised version.'
            }
            $status.Text = (T 'installing')
            $status.Refresh()
            Stop-Client $InstallRoot
            $closed = $true
            $state = Install-Staged $InstallRoot $stage
            Start-Client $InstallRoot -Updated
            $state.phase = 'committed'
            Save-Journal $InstallRoot $state
            try { Clear-Transaction $InstallRoot } catch { }
            $script:busy = $false
            $form.Close()
        } catch {
            $reason = $_.Exception.Message
            try {
                if (Test-Path -LiteralPath (Join-Path $InstallRoot '.ot-update\journal.json')) { Stop-Client $InstallRoot }
                Restore-Transaction $InstallRoot
                if ($closed) { Start-Client $InstallRoot }
                $status.Text = (T 'failed') -f $reason
            } catch { $status.Text = (T 'recovery') -f $_.Exception.Message }
            $button.Enabled = $false
        } finally { $script:busy = $false }
    })
    [Windows.Forms.Application]::Run($form)
} finally {
    if ($form) { $form.Dispose() }
    $lock.Dispose()
    Remove-PrivateTemp $temp
}

exit 0
