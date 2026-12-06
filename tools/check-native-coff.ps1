# SPDX-License-Identifier: GPL-3.0-only
# Exercise the Windows x64 ABI, COFF relocations, and MinGW linker.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$ZovcPath,
    [Parameter(Mandatory = $true)]
    [string]$CompilerPath,
    [Parameter(Mandatory = $true)]
    [string]$ObjdumpPath,
    [Parameter(Mandatory = $true)]
    [string]$WorkDir
)

$ErrorActionPreference = 'Stop'
$ZovcPath = (Resolve-Path $ZovcPath).Path
$CompilerPath = (Resolve-Path $CompilerPath).Path
$ObjdumpPath = (Resolve-Path $ObjdumpPath).Path
New-Item -ItemType Directory -Force -Path $WorkDir | Out-Null
$WorkDir = (Resolve-Path $WorkDir).Path
$sourcePath = Join-Path $WorkDir 'native-coff.zov'
$librarySourcePath = Join-Path $WorkDir 'native-coff-library.zov'
$objectPath = Join-Path $WorkDir 'native-coff.o'
$exePath = Join-Path $WorkDir 'native-coff.exe'
$cPath = Join-Path $WorkDir 'native-coff-check.c'
$cExePath = Join-Path $WorkDir 'native-coff-check.exe'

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

export fn native_abs(value: i32) i32 = {
    return c::abs(value);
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
$relocations = & $ObjdumpPath -r $objectPath 2>&1 | Out-String
if ($LASTEXITCODE -ne 0 -or $relocations -notmatch 'IMAGE_REL_AMD64_REL32') {
    throw "COFF object is missing its AMD64 REL32 call relocation: $relocations"
}
$symbols = & $ObjdumpPath -t $objectPath 2>&1 | Out-String
if ($LASTEXITCODE -ne 0 -or $symbols -notmatch 'sum_six') {
    throw "COFF object is missing the exported function symbol: $symbols"
}

@'
extern int sum_six(int, int, int, int, int, int);
extern int native_abs(int);
int abs(int value)
{
    volatile int input = value;
    return input < 0 ? -input : input;
}
int main(void)
{
    return sum_six(1, 2, 3, 4, 5, 27) != 42 || native_abs(-17) != 17;
}
'@ | Set-Content -Encoding ascii -Path $cPath
$stdoutPath = Join-Path $WorkDir 'mingw-link.stdout.txt'
$stderrPath = Join-Path $WorkDir 'mingw-link.stderr.txt'
$linkProcess = Start-Process -FilePath $CompilerPath -ArgumentList @($cPath, $objectPath, '-o', $cExePath) -Wait -PassThru -NoNewWindow -RedirectStandardOutput $stdoutPath -RedirectStandardError $stderrPath
$linkOutput = ''
if (Test-Path $stdoutPath) { $linkOutput += Get-Content -Raw $stdoutPath }
if (Test-Path $stderrPath) { $linkOutput += Get-Content -Raw $stderrPath }
if ($linkProcess.ExitCode -ne 0) {
    throw "MinGW could not link the emitted COFF object (exit code $($linkProcess.ExitCode)): $linkOutput"
}
& $cExePath
if ($LASTEXITCODE -ne 0) {
    throw "C-to-Zov ABI probe returned $LASTEXITCODE, expected 0"
}

Write-Output 'PASS: Windows x64 ABI, PE/COFF relocations, MinGW link, and execution'
