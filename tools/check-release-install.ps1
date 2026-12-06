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
$archive = Join-Path $distRoot 'zov-windows-x86_64.tar.gz'
if (-not (Test-Path -LiteralPath $archive -PathType Leaf)) {
    throw "Expected release archive is missing: $archive"
}

$workRoot = [IO.Path]::GetFullPath($WorkDir)
if (Test-Path -LiteralPath $workRoot) {
    Remove-Item -LiteralPath $workRoot -Recurse -Force
}
New-Item -ItemType Directory -Path $workRoot -Force | Out-Null
$prefix = Join-Path $workRoot 'prefix'
$zov = Join-Path $prefix 'bin\zov.exe'
$zovc = Join-Path $prefix 'bin\zovc.exe'
$installer = Join-Path $PSScriptRoot '..\install.ps1'

& $installer -FromDir $distRoot -Prefix $prefix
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
