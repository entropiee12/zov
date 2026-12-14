# SPDX-License-Identifier: GPL-3.0-only
# Exercise the Windows x64 ABI, COFF relocations, and MinGW linker.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$ZovcPath,
    [Parameter(Mandatory = $true)]
    [string]$ObjdumpPath,
    [Parameter(Mandatory = $true)]
    [string]$WorkDir
)

$ErrorActionPreference = 'Stop'
$ZovcPath = (Resolve-Path $ZovcPath).Path
$ObjdumpPath = (Resolve-Path $ObjdumpPath).Path
# The compiler is linked to MSYS2 runtime DLLs; make the matching MinGW bin
# directory available when PowerShell launches it outside an MSYS2 shell.
$mingwBin = Split-Path -Parent $ObjdumpPath
$env:PATH = "$mingwBin;$env:PATH"
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
$WorkDir = (Resolve-Path $WorkDir).Path
$sourcePath = Join-Path $WorkDir 'native-coff.zov'
$librarySourcePath = Join-Path $WorkDir 'native-coff-library.zov'
$objectPath = Join-Path $WorkDir 'native-coff.o'
$exePath = Join-Path $WorkDir 'native-coff.exe'

@'
use <stdlib.h> as c;

export fn sum_six(a: i32, b: i32, c: i32, d: i32, e: i32, f: i32) i32 = {
    return a + b + c + d + e + f;
};

fn main() i32 = {
    return sum_six(1, 2, 3, 4, 5, 27) - c::abs(42);
};
'@ | Set-Content -Encoding ascii -Path $sourcePath

& $ZovcPath --backend=native $sourcePath -o $exePath
if ($LASTEXITCODE -ne 0) {
    throw "native PE executable link failed with exit code $LASTEXITCODE"
}
& $exePath
if ($LASTEXITCODE -ne 0) {
    throw "native PE executable returned $LASTEXITCODE, expected 0"
}

@'
use <stdlib.h> as c;

export fn sum_six(a: i32, b: i32, c: i32, d: i32, e: i32, f: i32) i32 = {
    return a + b + c + d + e + f;
};

'@ | Set-Content -Encoding ascii -Path $librarySourcePath
& $ZovcPath --backend=native --emit-obj $librarySourcePath -o $objectPath
if ($LASTEXITCODE -ne 0) {
    throw "native COFF object emission failed with exit code $LASTEXITCODE"
}

$format = & $ObjdumpPath -f $objectPath 2>&1 | Out-String
if ($LASTEXITCODE -ne 0 -or $format -notmatch 'pe-x86-64') {
    throw "object is not recognized as AMD64 COFF: $format"
}
$symbols = & $ObjdumpPath -t $objectPath 2>&1 | Out-String
if ($LASTEXITCODE -ne 0 -or $symbols -notmatch '\(scl\s+2\).*sum_six') {
    throw "COFF object is missing the exported function symbol: $symbols"
}


Write-Output 'PASS: Windows x64 ABI, PE/COFF object export, external C call, link, and execution'
