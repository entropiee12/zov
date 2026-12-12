# SPDX-License-Identifier: BSD-2-Clause
[CmdletBinding()]
param(
    [string]$Version = 'latest',
    [string]$Prefix = (Join-Path $env:LOCALAPPDATA 'Programs\Zov'),
    [string]$FromDir,
    [switch]$AddToPath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$architecture = $env:PROCESSOR_ARCHITEW6432
if (-not $architecture) {
    $architecture = $env:PROCESSOR_ARCHITECTURE
}
if ($architecture -notin @('AMD64', 'x86_64')) {
    throw "Windows releases currently support x86-64 only; detected '$architecture'."
}

$repository = 'entropiee12/zov'
$archive = 'zov-windows-x86_64.tar.gz'
$temporaryRoot = Join-Path ([IO.Path]::GetTempPath()) ('zov-install-' + [guid]::NewGuid().ToString('N'))
$archivePath = Join-Path $temporaryRoot $archive
$extractPath = Join-Path $temporaryRoot 'extract'

function Test-ArchiveChecksum([string]$ManifestPath, [string]$FilePath, [string]$FileName) {
    $escapedName = [regex]::Escape($FileName)
    $checksumLines = @(Get-Content -LiteralPath $ManifestPath |
        Where-Object { $_ -match "^[0-9A-Fa-f]{64}\s+\*?$escapedName$" })
    if ($checksumLines.Count -ne 1) {
        throw "Expected exactly one checksum entry for $FileName in $ManifestPath."
    }
    $checksumLine = $checksumLines[0]
    if ($checksumLine -notmatch "^([0-9A-Fa-f]{64})\s+\*?$escapedName$") {
        throw "Checksum entry for $FileName is invalid in $ManifestPath."
    }

    $expected = $Matches[1].ToLowerInvariant()
    $actual = (Get-FileHash -LiteralPath $FilePath -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($actual -ne $expected) {
        throw "SHA-256 verification failed for $FileName."
    }
}

try {
    New-Item -ItemType Directory -Path $temporaryRoot -Force | Out-Null

    if ($FromDir) {
        $sourceDirectory = (Resolve-Path -LiteralPath $FromDir).Path
        $sourceArchive = Join-Path $sourceDirectory $archive
        if (-not (Test-Path -LiteralPath $sourceArchive -PathType Leaf)) {
            throw "Archive not found: $sourceArchive"
        }
        Copy-Item -LiteralPath $sourceArchive -Destination $archivePath
        $manifestPath = Join-Path $sourceDirectory 'SHA256SUMS'
        if (-not (Test-Path -LiteralPath $manifestPath -PathType Leaf)) {
            throw "Checksum manifest not found: $manifestPath"
        }
        Test-ArchiveChecksum $manifestPath $archivePath $archive
    }
    else {
        if ($Version -eq 'latest') {
            $releaseUrl = "https://github.com/$repository/releases/latest/download"
        }
        else {
            $tag = [Uri]::EscapeDataString($Version)
            $releaseUrl = "https://github.com/$repository/releases/download/$tag"
        }

        $manifestPath = Join-Path $temporaryRoot 'SHA256SUMS'
        Invoke-WebRequest -UseBasicParsing -Uri "$releaseUrl/SHA256SUMS" -OutFile $manifestPath
        Invoke-WebRequest -UseBasicParsing -Uri "$releaseUrl/$archive" -OutFile $archivePath
        Test-ArchiveChecksum $manifestPath $archivePath $archive
    }

    $tar = Get-Command tar.exe -ErrorAction SilentlyContinue
    if (-not $tar) {
        throw 'tar.exe is required to extract the release archive. Install a current Windows version and try again.'
    }
    New-Item -ItemType Directory -Path $extractPath -Force | Out-Null
    & $tar.Source -xzf $archivePath -C $extractPath
    if ($LASTEXITCODE -ne 0) {
        throw "Archive extraction failed with exit code $LASTEXITCODE."
    }

    $resolvedPrefix = [IO.Path]::GetFullPath($Prefix)
    New-Item -ItemType Directory -Path $resolvedPrefix -Force | Out-Null
    Get-ChildItem -LiteralPath $extractPath -Force | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination $resolvedPrefix -Recurse -Force
    }

    $zovPath = Join-Path $resolvedPrefix 'bin\zov.exe'
    $zovcPath = Join-Path $resolvedPrefix 'bin\zovc.exe'
    if (-not (Test-Path -LiteralPath $zovPath -PathType Leaf) -or
        -not (Test-Path -LiteralPath $zovcPath -PathType Leaf)) {
        throw "Installation is incomplete: expected zov.exe and zovc.exe under $resolvedPrefix\bin."
    }

    if ($AddToPath) {
        $binPath = Join-Path $resolvedPrefix 'bin'
        $userPath = [Environment]::GetEnvironmentVariable('Path', 'User')
        $pathEntries = @($userPath -split ';' | ForEach-Object { $_.Trim().TrimEnd('\') })
        if ($pathEntries -notcontains $binPath.TrimEnd('\')) {
            $updatedPath = (@($pathEntries | Where-Object { $_ }) + $binPath) -join ';'
            [Environment]::SetEnvironmentVariable('Path', $updatedPath, 'User')
        }
        if (($env:Path -split ';') -notcontains $binPath) {
            $env:Path = "$binPath;$env:Path"
        }
    }

    Write-Host "Installed Zov to $resolvedPrefix"
    if (-not $AddToPath) {
        Write-Host "Add $resolvedPrefix\bin to your PATH or rerun with -AddToPath."
    }
}
finally {
    if (Test-Path -LiteralPath $temporaryRoot) {
        Remove-Item -LiteralPath $temporaryRoot -Recurse -Force
    }
}
