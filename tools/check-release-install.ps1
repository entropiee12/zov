# Verify a Windows release archive through the native PowerShell installer.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$DistDir,
    [Parameter(Mandatory = $true)]
    [string]$WorkDir,
    [Parameter(Mandatory = $true)]
    [string]$CompilerPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$distRoot = (Resolve-Path -LiteralPath $DistDir).Path
$installer = Join-Path $PSScriptRoot '..\install.ps1'
$archive = Join-Path $distRoot 'zov-windows-x86_64.tar.gz'
if (-not (Test-Path -LiteralPath $archive -PathType Leaf)) {
    throw "Expected release archive is missing: $archive"
}
$releaseManifest = Join-Path $distRoot 'SHA256SUMS'
if (-not (Test-Path -LiteralPath $releaseManifest -PathType Leaf)) {
    throw "Checksum manifest is missing: $releaseManifest"
}

$workRoot = [IO.Path]::GetFullPath($WorkDir)
if (Test-Path -LiteralPath $workRoot) {
    Remove-Item -LiteralPath $workRoot -Recurse -Force
}
New-Item -ItemType Directory -Path $workRoot -Force | Out-Null
$verifiedDist = Join-Path $workRoot 'dist'
New-Item -ItemType Directory -Path $verifiedDist -Force | Out-Null
Copy-Item -LiteralPath $archive -Destination $verifiedDist
$verifiedManifest = Join-Path $verifiedDist 'SHA256SUMS'
Copy-Item -LiteralPath $releaseManifest -Destination $verifiedManifest
$verifiedArchive = Join-Path $verifiedDist 'zov-windows-x86_64.tar.gz'
$archiveHash = (Get-FileHash -LiteralPath $verifiedArchive -Algorithm SHA256).Hash.ToLowerInvariant()

$missingManifest = Join-Path $workRoot 'missing-manifest'
New-Item -ItemType Directory -Path $missingManifest -Force | Out-Null
Copy-Item -LiteralPath $archive -Destination $missingManifest
$missingRejected = $false
$missingError = ''
try {
    & $installer -FromDir $missingManifest -Prefix (Join-Path $workRoot 'missing-prefix')
}
catch {
    $missingRejected = $true
    $missingError = $_.Exception.Message
}
if (-not $missingRejected -or $missingError -notlike 'Checksum manifest not found:*') {
    throw 'Installer accepted an archive without SHA256SUMS.'
}

$mismatchedManifest = Join-Path $workRoot 'mismatched-manifest'
New-Item -ItemType Directory -Path $mismatchedManifest -Force | Out-Null
Copy-Item -LiteralPath $archive -Destination $mismatchedManifest
Set-Content -LiteralPath (Join-Path $mismatchedManifest 'SHA256SUMS') `
    -Value (('0' * 64) + '  zov-windows-x86_64.tar.gz') -NoNewline
$mismatchRejected = $false
$mismatchError = ''
try {
    & $installer -FromDir $mismatchedManifest -Prefix (Join-Path $workRoot 'mismatched-prefix')
}
catch {
    $mismatchRejected = $true
    $mismatchError = $_.Exception.Message
}
if (-not $mismatchRejected -or $mismatchError -notlike 'SHA-256 verification failed for*') {
    throw 'Installer accepted an archive with a mismatched checksum.'
}

$missingEntry = Join-Path $workRoot 'missing-entry'
New-Item -ItemType Directory -Path $missingEntry -Force | Out-Null
Copy-Item -LiteralPath $archive -Destination $missingEntry
Set-Content -LiteralPath (Join-Path $missingEntry 'SHA256SUMS') `
    -Value ("$archiveHash  another-archive.tar.gz") -NoNewline
$entryRejected = $false
$entryError = ''
try {
    & $installer -FromDir $missingEntry -Prefix (Join-Path $workRoot 'missing-entry-prefix')
}
catch {
    $entryRejected = $true
    $entryError = $_.Exception.Message
}
if (-not $entryRejected -or $entryError -notlike 'Expected exactly one checksum entry*') {
    throw 'Installer accepted a manifest without the archive checksum entry.'
}

$duplicateEntries = Join-Path $workRoot 'duplicate-entries'
New-Item -ItemType Directory -Path $duplicateEntries -Force | Out-Null
Copy-Item -LiteralPath $archive -Destination $duplicateEntries
$duplicateLine = "$archiveHash  zov-windows-x86_64.tar.gz"
Set-Content -LiteralPath (Join-Path $duplicateEntries 'SHA256SUMS') `
    -Value @($duplicateLine, $duplicateLine)
$duplicateRejected = $false
$duplicateError = ''
try {
    & $installer -FromDir $duplicateEntries -Prefix (Join-Path $workRoot 'duplicate-prefix')
}
catch {
    $duplicateRejected = $true
    $duplicateError = $_.Exception.Message
}
if (-not $duplicateRejected -or $duplicateError -notlike 'Expected exactly one checksum entry*') {
    throw 'Installer accepted duplicate checksum entries for the archive.'
}

$prefix = Join-Path $workRoot 'prefix'
$zov = Join-Path $prefix 'bin\zov.exe'
$zovc = Join-Path $prefix 'bin\zovc.exe'
& $installer -FromDir $verifiedDist -Prefix $prefix
foreach ($file in @(
    $zov,
    $zovc,
    (Join-Path $prefix 'lib\std\io.zov'),
    (Join-Path $prefix 'include\runtime\zov_rt.h'),
    (Join-Path $prefix 'share\licenses\zov\LICENSE_GPLv3'),
    (Join-Path $prefix 'share\licenses\zov\LICENSE_BSD-2'),
    (Join-Path $prefix 'share\licenses\zov\LICENSE_CC-BY-4.0')
)) {
    if (-not (Test-Path -LiteralPath $file -PathType Leaf)) {
        throw "Installed release is missing: $file"
    }
}

$licenseFiles = @(
    @{
        Installed = Join-Path $prefix 'share\licenses\zov\LICENSE_GPLv3'
        Canonical = Join-Path $PSScriptRoot '..\LICENSES\GPL-3.0-only.txt'
    },
    @{
        Installed = Join-Path $prefix 'share\licenses\zov\LICENSE_BSD-2'
        Canonical = Join-Path $PSScriptRoot '..\LICENSES\BSD-2-Clause.txt'
    },
    @{
        Installed = Join-Path $prefix 'share\licenses\zov\LICENSE_CC-BY-4.0'
        Canonical = Join-Path $PSScriptRoot '..\LICENSES\CC-BY-4.0.txt'
    }
)
foreach ($license in $licenseFiles) {
    $installedHash = (Get-FileHash -LiteralPath $license.Installed -Algorithm SHA256).Hash
    $canonicalHash = (Get-FileHash -LiteralPath $license.Canonical -Algorithm SHA256).Hash
    if ($installedHash -ne $canonicalHash) {
        throw "Installed license does not match canonical text: $($license.Installed)"
    }
}

$compilerDirectory = Split-Path -Parent $CompilerPath
$compilerName = Split-Path -Leaf $CompilerPath
if (-not (Test-Path -LiteralPath $CompilerPath -PathType Leaf)) {
    throw "Windows C compiler not found: $CompilerPath"
}
$env:ZOV_CC = $compilerName
$env:ZOV_STD_PATH = Join-Path $prefix 'lib\std'
$msysRoot = Split-Path -Parent (Split-Path -Parent $compilerDirectory)
$msysUsrBin = Join-Path $msysRoot 'usr\bin'
$env:Path = "$($prefix)\bin;$compilerDirectory;$msysUsrBin;$env:SystemRoot\System32"

& $zov --version
if ($LASTEXITCODE -ne 0) { throw "zov --version failed with exit code $LASTEXITCODE." }
& $zovc --version
if ($LASTEXITCODE -ne 0) { throw "zovc --version failed with exit code $LASTEXITCODE." }
& $zov pkg version
if ($LASTEXITCODE -ne 0) { throw "zov pkg version failed with exit code $LASTEXITCODE." }
& $zovc pkg version
if ($LASTEXITCODE -ne 0) { throw "zovc pkg version failed with exit code $LASTEXITCODE." }

$source = Join-Path $workRoot 'hello.zov'
$output = Join-Path $workRoot 'hello.exe'
@'
export fn main() i32 = {
    return 0;
};
'@ | Set-Content -LiteralPath $source -Encoding Ascii

Push-Location $workRoot
try {
    & $zovc $source -o $output
    if ($LASTEXITCODE -ne 0) { throw "Compiling hello.zov failed with exit code $LASTEXITCODE." }
    & $output
    if ($LASTEXITCODE -ne 0) { throw "Running hello.exe failed with exit code $LASTEXITCODE." }
}
finally {
    Pop-Location
}

Write-Host 'PASS: Windows archive, PowerShell installer, clean commands, and hello world'
