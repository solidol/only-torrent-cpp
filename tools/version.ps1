# +------------------------------------------------------------------+
# | EN  Reserves build numbers and emits Windows version metadata.   |
# | UK  Резервує номери збірок і генерує метадані версії Windows.       |
# +------------------------------------------------------------------+
param(
    [switch]$NextRelease,
    [switch]$NextBuild,
    [string]$Header
)

$ErrorActionPreference = 'Stop'
$versionPath = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\version.json'))
$sha = [Security.Cryptography.SHA256]::Create()
try {
    $pathId = [BitConverter]::ToString($sha.ComputeHash(
        [Text.Encoding]::UTF8.GetBytes($versionPath.ToUpperInvariant()))).Replace('-', '')
} finally {
    $sha.Dispose()
}
$mutex = [Threading.Mutex]::new($false, "OnlyTorrentVersion-$pathId")
try {
    try {
        $locked = $mutex.WaitOne([TimeSpan]::FromSeconds(30))
    } catch [Threading.AbandonedMutexException] {
        $locked = $true
    }
    if (-not $locked) { throw 'Timed out waiting for the version lock.' }

    $version = Get-Content -Raw -LiteralPath $versionPath | ConvertFrom-Json
    foreach ($field in 'major', 'minor', 'release', 'build') {
        $value = $version.$field
        if (($value -isnot [int] -and $value -isnot [long]) -or $value -lt 0 -or $value -gt 65535) {
            throw "Invalid VERSIONINFO field: $field"
        }
    }
    if ($version.release -gt 10) { throw 'Release must be 0..10 (0 is the initial release).' }
    if ($NextRelease) {
        if ($version.release -eq 10) {
            $version.minor++
            $version.release = 1
        } else {
            $version.release++
        }
    }
    if ($NextBuild) { $version.build++ }
    if ($version.minor -gt 65535 -or $version.build -gt 65535) {
        throw 'Windows VERSIONINFO field exceeds 65535.'
    }
    if ($NextRelease -or $NextBuild) {
        # Reserve the number before generating the header, even if the build later fails.
        $tempPath = "$versionPath.$PID.tmp"
        [IO.File]::WriteAllText($tempPath, ($version | ConvertTo-Json) + [Environment]::NewLine)
        [IO.File]::Replace($tempPath, $versionPath, [NullString]::Value)
    }

    $parts = @($version.major, $version.minor, $version.release, $version.build)
    $number = $parts -join '.'
    if ($Header) {
        $destination = [IO.Path]::GetFullPath($Header)
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination))
        $headerText = @"
// +-----------------------------------------------------------------+
// | EN  Defines the version reserved for this build.                |
// | UK  Визначає версію, зарезервовану для цієї збірки.                |
// +-----------------------------------------------------------------+
#define OT_VERSION_NUMBERS $($parts -join ',')
#define OT_VERSION_TEXT "$number"
#define OT_VERSION_WIDE L"$number"
"@
        [IO.File]::WriteAllText($destination, $headerText + [Environment]::NewLine,
            [Text.UTF8Encoding]::new($false))
    }
    Write-Output $number
} finally {
    if ($locked) { $mutex.ReleaseMutex() }
    $mutex.Dispose()
}
